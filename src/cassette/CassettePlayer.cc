// SPDX-License-Identifier: GPL-2.0-or-later
// TODO:
// - improve consistency when a reset occurs: tape is removed when you were
//   recording, but it is not removed when you were playing
// - specify prefix for auto file name generation when recording (setting?)
// - append to existing wav files when recording (record command), but this is
//   basically a special case (pointer at the end) of:
// - (partly) overwrite an existing wav file from any given time index
// - seek in cassette images for the next and previous file (using empty space?)
// - (partly) overwrite existing wav files with new tape data (not very hi prio)
// - handle read-only cassette images (e.g.: CAS images or WAV files with a RO
//   flag): refuse to go to record mode when those are selected
// - smartly auto-set the position of tapes: if you insert an existing WAV
//   file, it will have the position at the start, assuming PLAY mode by
//   default.  When specifying record mode at insert (somehow), it should be
//   at the back.
//   Alternatively, we could remember the index in tape images by storing the
//   index in some persistent data file with its SHA1 sum as it was as we last
//   saw it. When there are write actions to the tape, the hash has to be
//   recalculated and replaced in the data file. An optimization would be to
//   first simply check on the length of the file and fall back to SHA1 if that
//   results in multiple matches.

#include "CassettePlayer.hh"

#include "CasImage.hh"
#include "CassettePort.hh"
#include "TsxImage.hh"
#include "WavImage.hh"

#include "CommandController.hh"
#include "CommandException.hh"
#include "Connector.hh"
#include "DeviceConfig.hh"
#include "DynamicClock.hh"
#include "EmuDuration.hh"
#include "File.hh"
#include "FileContext.hh"
#include "FileOperations.hh"
#include "FilePool.hh"
#include "GlobalSettings.hh"
#include "HardwareConfig.hh"
#include "MSXCliComm.hh"
#include "MSXMotherBoard.hh"
#include "Reactor.hh"
#include "ReverseManager.hh"
#include "TclObject.hh"
#include "WavWriter.hh"
#include "XMLElement.hh"

#include "checked_cast.hh"
#include "narrow.hh"
#include "serialize.hh"
#include "unreachable.hh"
#include "xrange.hh"

#include <algorithm>
#include <cassert>
#include <memory>

namespace openmsx {

using namespace std::literals;

// TODO: this description is not entirely accurate, but it is used
// as an identifier for this audio device in e.g. Catapult. We should
// use another way to identify audio devices A.S.A.P.!
static constexpr zstring_view DESCRIPTION = "Cassetteplayer, use to read .cas or .wav files.";

static constexpr unsigned DUMMY_INPUT_RATE = 44100; // actual rate depends on .cas/.wav file
static constexpr unsigned RECORD_FREQ = 44100;
static constexpr double RECIP_RECORD_FREQ = 1.0 / RECORD_FREQ;
static constexpr double OUTPUT_AMP = 60.0;

static zstring_view getCassettePlayerName()
{
	return "cassetteplayer";
}

CassettePlayer::CassettePlayer(HardwareConfig& hwConf)
	: ResampledSoundDevice(
		hwConf.getMotherBoard(), getCassettePlayerName(),
		static_string_view{static_string_view::lifetime_ok_tag{}, DESCRIPTION},
		1, DUMMY_INPUT_RATE, Output::MONO)
	, syncEndOfTape(hwConf.getMotherBoard().getScheduler())
	, syncAudioEmu (hwConf.getMotherBoard().getScheduler())
	, motherBoard(hwConf.getMotherBoard())
	, cassettePlayerCommand(
		this,
		motherBoard.getCommandController(),
		motherBoard.getStateChangeDistributor(),
		motherBoard.getScheduler())
	, loadingIndicator(
		motherBoard.getReactor().getGlobalSettings().getThrottleManager())
	, autoRunSetting(
		motherBoard.getCommandController(),
		"autoruncassettes", "automatically try to run cassettes", true)
{
	static XMLElement* xml = [] {
		auto& doc = XMLDocument::getStaticDocument();
		XMLElement* result = doc.allocateElement("cassetteplayer");
		result->setFirstChild(doc.allocateElement("sound"))
		      ->setFirstChild(doc.allocateElement("volume", "5000"));
		return result;
	}();
	registerSound(DeviceConfig(hwConf, *xml));

	motherBoard.registerMediaProvider(getCassettePlayerName(), *this);
	motherBoard.getMSXCliComm().update(CliComm::UpdateType::HARDWARE, getCassettePlayerName(), "add");

	removeTape(EmuTime::zero());
}

CassettePlayer::~CassettePlayer()
{
	unregisterSound();
	if (auto* c = getConnector()) {
		c->unplug(getCurrentTime());
	}
	motherBoard.unregisterMediaProvider(*this);
	motherBoard.getMSXCliComm().update(CliComm::UpdateType::HARDWARE, getCassettePlayerName(), "remove");
}

void CassettePlayer::getMediaInfo(TclObject& result)
{
	result.addDictKeyValues("target", getImageName().getResolved(),
	                        "state", getStateString(),
	                        "position", getTapePos(getCurrentTime()),
	                        "length", getTapeLength(getCurrentTime()),
	                        "motorcontrol", motorControl);
}

void CassettePlayer::setMedia(const TclObject& info, EmuTime time)
{
	// This restores the tape. It does not restore the position in the tape
	// or the state of the cassetteplayer, and it does not autorun the tape.
	auto target = info.getOptionalDictValue(TclObject("target"));
	if (!target) return;
	if (auto trgt = target->getString(); trgt.empty()) {
		removeTape(time);
	} else {
		playTape(Filename(trgt), time, false);
	}
}

void CassettePlayer::autoRun()
{
	if (!playImage) return;
	if (motherBoard.getReverseManager().isReplaying()) {
		// Don't execute the loading commands (keyboard type commands)
		// when we're replaying a recording. Because the recording
		// already contains those commands.
		return;
	}

	// try to automatically run the tape, if that's set
	using enum CassetteImage::FileType;
	auto type = playImage->getFirstFileType();
	if (!autoRunSetting.getBoolean() || type == UNKNOWN) {
		return;
	}
	bool is_SVI = motherBoard.getMachineType() == "SVI"; // assume all other are 'MSX*' (might not be correct for 'Coleco')
	std::string_view H_READ = is_SVI ? "0xFE8E"sv : "0xFF07"sv; // Hook for Ready
	std::string_view H_MAIN = is_SVI ? "0xFE94"sv : "0xFF0C"sv; // Hook for Main Loop
	std::string_view instr1, instr2;
	switch (type) {
		case ASCII:
			instr1 = R"({RUN\"CAS:\"\r})";
			break;
		case BINARY:
			instr1 = R"({BLOAD\"CAS:\",R\r})";
			break;
		case BASIC:
			// Note that CLOAD:RUN won't work: BASIC ignores stuff
			// after the CLOAD command. That's why it's split in two.
			instr1 = "{CLOAD\\r}";
			instr2 = "{RUN\\r}";
			break;
		default:
			UNREACHABLE; // Shouldn't be possible
	}
	// Breakpoints are shared by all machines, so the state is kept per
	// machine (indexed by machine ID): the breakpoint, and the tape to type
	// the instructions for.
	auto id = motherBoard.getMachineID();
	std::string command = strCat(
		"namespace eval ::openmsx {\n"
		"  variable auto_run_bp\n"
		"  variable auto_run_tape\n"

		"  proc auto_run_forget {id} {\n"
		"    variable auto_run_bp\n"
		"    variable auto_run_tape\n"
		// the breakpoint may have been removed by the user
		"    catch {debug remove_bp $auto_run_bp($id)}\n"
		"    unset auto_run_bp($id) auto_run_tape($id)\n"
		"  }\n"

		"  proc auto_run_cb {id args} {\n"
		"    variable auto_run_bp\n"
		"    variable auto_run_tape\n"

		// Another machine hit the hook: leave it for the one that has
		// the tape.
		"    if {[machine] ne $id && $id in [list_machines]} return\n"

		"    set tape $auto_run_tape($id)\n"
		"    auto_run_forget $id\n"

		// Only type when the active machine has the tape. It doesn't
		// when the tape was ejected, or when the machine is gone (e.g.
		// switched to another machine), unless the machine was
		// replaced (reverse, loadstate of this session), which gives
		// it a new machine ID.
		// The tape check alone can't tell a replaced machine from
		// another machine that has the same tape (e.g. when the
		// machine with this autorun was deleted). That other machine
		// has normally already read from the tape, while a replaced
		// machine that still waits for its autorun hasn't. So at the
		// first hook (H_READ, which types nothing: '{}'), only type
		// when the tape hasn't been read yet. The next instructions
		// (RUN after CLOAD) follow the loading, so they're not checked.
		// The position isn't exactly 0 then: the motor runs briefly at
		// each reset (on an NMS 8250 it's 13us when BASIC is ready).
		// So allow up to a second: the first file only starts after
		// seconds of silence and leader tone (for a CAS image: 2s of
		// silence, then about 2.1s of leader tone).
		"    if {[catch {machine_info media cassetteplayer} m] ||\n"
		"        [dict get $m target] ne $tape ||\n"
		"        ([lindex $args 0] eq \"{}\" && [dict get $m position] >= 1)} return\n"

		// Without the 0.2s delay here, the type command gets messed up
		// on MSX1 machines for some reason (starting to type too early?)
		// When using 0.1s delay only, the typing works, but still some
		// things go wrong on some machines with some games (see #1509
		// for instance)
		"    after time 0.2 \"type [lindex $args 0]\"\n"

		"    set next [lrange $args 1 end]\n"
		"    if {[llength $next] == 0} return\n"

		// H_READ is used by some firmwares; we need to hook the
		// H_MAIN that happens immediately after H_READ.
		"    set id [machine]\n"
		"    set auto_run_tape($id) $tape\n"
		"    set cmd \"openmsx::auto_run_cb $id $next\"\n"
		"    set auto_run_bp($id) [debug set_bp ", H_MAIN, " 1 \"$cmd\"]\n"
		"  }\n"

		// Forget the machines that are gone, e.g. switched to another
		// machine before the breakpoint was hit, and the previous
		// autorun of this machine.
		"  foreach m [array names auto_run_bp] {\n"
		"    if {$m ni [list_machines] || $m eq \"", id, "\"} {auto_run_forget $m}\n"
		"  }\n"
		"  set auto_run_bp(", id, ") [debug set_bp ", H_READ, " 1 {\n"
		"    openmsx::auto_run_cb ", id, " {{}} ", instr1, ' ', instr2, "\n"
		"  }]\n"
		"}\n",
		makeTclList("set", tmpStrCat("::openmsx::auto_run_tape(", id, ')'),
		            getImageName().getResolved()).getString(), '\n',

		// re-trigger hook(s), needed when already booted in BASIC
		id, "::type_via_keyboard \'\\r\n");
	try {
		motherBoard.getCommandController().executeCommand(command);
	} catch (CommandException& e) {
		motherBoard.getMSXCliComm().printWarning(
			"Error executing loading instruction using command \"",
			command, "\" for AutoRun: ",
			e.getMessage(), "\n Please report a bug.");
	}
}

std::string CassettePlayer::getStateString() const
{
	switch (getState()) {
		using enum State;
		case PLAY:   return "play";
		case RECORD: return "record";
		case STOP:   return "stop";
	}
	UNREACHABLE;
}

bool CassettePlayer::isRolling() const
{
	// Is the tape 'rolling'?
	// is true when:
	//  not in stop mode (there is a tape inserted and not at end-of-tape)
	//  AND [ user forced playing (motorControl=off) OR motor enabled by
	//        software (motor=on) ]
	return (getState() != State::STOP) && (motor || !motorControl);
}

double CassettePlayer::getTapePos(EmuTime time)
{
	sync(time);
	if (getState() == State::RECORD) {
		// we record 8-bit mono, so bytes == samples
		return (double(recordImage->getBytes()) + partialInterval) * RECIP_RECORD_FREQ;
	} else {
		return tapePos.toDouble();
	}
}

void CassettePlayer::setTapePos(EmuTime time, double newPos)
{
	assert(getState() != State::RECORD);
	sync(time);
	auto pos = std::clamp(newPos, 0.0, getTapeLength(time));
	tapePos = EmuTime::zero() + EmuDuration::sec(pos);
	wind(time);
}

double CassettePlayer::getTapeLength(EmuTime time)
{
	if (playImage) {
		return playImage->getEndTime().toDouble();
	} else if (getState() == State::RECORD) {
		return getTapePos(time);
	} else {
		return 0.0;
	}
}

void CassettePlayer::checkInvariants() const
{
	switch (getState()) {
	case State::STOP:
		assert(!recordImage);
		if (playImage) {
			// we're at end-of tape
			assert(!getImageName().empty());
		} else {
			// no tape inserted, imageName may or may not be empty
		}
		break;
	case State::PLAY:
		assert(!getImageName().empty());
		assert(!recordImage);
		assert(playImage);
		break;
	case State::RECORD:
		assert(!getImageName().empty());
		assert(recordImage);
		assert(!playImage);
		break;
	default:
		UNREACHABLE;
	}
}

void CassettePlayer::setState(State newState, const Filename& newImage,
                              EmuTime time)
{
	sync(time);

	// set new state if different from old state
	State oldState = getState();
	if (oldState == newState) return;

	// cannot directly switch from PLAY to RECORD or vice-versa,
	// (should always go via STOP)
	assert(!((oldState == State::PLAY)   && (newState == State::RECORD)));
	assert(!((oldState == State::RECORD) && (newState == State::PLAY)));

	// stuff for leaving the old state
	//  'recordImage==nullptr' can happen in case of loadstate.
	if ((oldState == State::RECORD) && recordImage) {
		flushOutput();
		bool empty = recordImage->isEmpty();
		recordImage.reset();
		if (empty) {
			// delete the created WAV file, as it is useless
			FileOperations::unlink(getImageName().getResolved()); // ignore errors
			setImageName(Filename());
		}
	}

	// actually switch state
	state = newState;
	setImageName(newImage);

	// stuff for entering the new state
	if (newState == State::RECORD) {
		partialOut = 0.0;
		partialInterval = 0.0;
		lastX = lastOutput ? OUTPUT_AMP : -OUTPUT_AMP;
		lastY = 0.0;
	}
	motherBoard.getMSXCliComm().update(
		CliComm::UpdateType::STATUS, "cassetteplayer", getStateString());

	updateLoadingState(time); // sets SP for tape-end detection

	checkInvariants();
}

void CassettePlayer::updateLoadingState(EmuTime time)
{
	assert(prevSyncTime == time); // sync() must be called
	// TODO also set loadingIndicator for RECORD?
	// note: we don't use isRolling()
	loadingIndicator.update(motor && (getState() == State::PLAY));

	syncEndOfTape.removeSyncPoint();
	if (isRolling() && (getState() == State::PLAY)) {
		syncEndOfTape.setSyncPoint(time + (playImage->getEndTime() - tapePos));
	}
}

void CassettePlayer::setImageName(const Filename& newImage)
{
	casImage = newImage;
	motherBoard.getMSXCliComm().update(
		CliComm::UpdateType::MEDIA, "cassetteplayer", casImage.getResolved());
}

void CassettePlayer::insertTape(const Filename& filename, EmuTime time)
{
	if (!filename.empty()) {
		FilePool& filePool = motherBoard.getReactor().getFilePool();
		std::string msgWav, msgCas, msgTsx;
		std::unique_ptr<CassetteImage> newImage;
		if (!newImage) {
			try {
				// first try WAV
				newImage = std::make_unique<WavImage>(filename, filePool);
			} catch (MSXException& e) {
				msgWav = std::move(e).getMessage();
			}
		}
		if (!newImage) {
			try {
				// if that fails use CAS
				newImage = std::make_unique<CasImage>(filename, filePool,
					motherBoard.getMSXCliComm());
			} catch (MSXException& e) {
				msgCas = std::move(e).getMessage();
			}
		}
		if (!newImage) {
			try {
				// if that fails use TSX
				newImage = std::make_unique<TsxImage>(
					filename, filePool,
					motherBoard.getMSXCliComm());
			} catch (MSXException& e) {
				msgTsx = std::move(e).getMessage();
			}
		}
		if (!newImage) {
			throw MSXException(
				"Failed to insert image: "
				"tried WAV: \"", msgWav, "\""
				", CAS: \"", msgCas, "\""
				" and TSX: \"", msgTsx, "\".");
		}
		playImage = std::move(newImage);
	} else {
		// This is a bit tricky, consider this scenario: we switch from
		// RECORD->PLAY, but we didn't actually record anything: The
		// removeTape() call above (indirectly) deletes the empty
		// recorded wav image and also clears imageName. Now because
		// the 'filename' parameter is passed by reference, and because
		// getImageName() returns a reference, this 'filename'
		// parameter now also is an empty string.
	}

	// possibly recreate resampler
	if (unsigned inputRate = playImage ? playImage->getFrequency() : 44100;
	    inputRate != getInputRate()) {
		setInputRate(inputRate);
		createResampler();
	}

	// trigger (re-)query of getAmplificationFactorImpl()
	setSoftwareVolume(1.0f, time);

	setImageName(filename);
}

void CassettePlayer::playTape(const Filename& filename, EmuTime time, bool doAutoRun)
{
	// Temporally go to STOP state:
	// RECORD: First close the recorded image. Otherwise it goes wrong
	//         if you switch from RECORD->PLAY on the same image.
	// PLAY: Go to stop because we temporally violate some invariants
	//       (tapePos can be beyond end-of-tape).
	setState(State::STOP, getImageName(), time); // keep current image
	insertTape(filename, time);
	rewind(time, doAutoRun); // sets PLAY mode
}

void CassettePlayer::rewind(EmuTime time, bool doAutoRun)
{
	sync(time); // before tapePos changes
	assert(getState() != State::RECORD);
	tapePos = EmuTime::zero();
	audioPos = 0;
	wind(time);
	if (doAutoRun) autoRun();
}

void CassettePlayer::wind(EmuTime time)
{
	if (getImageName().empty()) {
		// no image inserted, do nothing
		assert(getState() == State::STOP);
	} else {
		// keep current image
		setState(State::PLAY, getImageName(), time);
	}
	updateLoadingState(time);
}

void CassettePlayer::recordTape(const Filename& filename, EmuTime time)
{
	removeTape(time); // flush (possible) previous recording
	recordImage = std::make_unique<Wav8Writer>(filename.getResolved(), 1, RECORD_FREQ);
	tapePos = EmuTime::zero();
	setState(State::RECORD, filename, time);
}

void CassettePlayer::removeTape(EmuTime time)
{
	// first stop with tape still inserted
	setState(State::STOP, getImageName(), time);
	// then remove the tape
	playImage.reset();
	tapePos = EmuTime::zero();
	setImageName({});
}

void CassettePlayer::setMotor(bool status, EmuTime time)
{
	if (status != motor) {
		sync(time);
		motor = status;
		updateLoadingState(time);
	}
}

void CassettePlayer::setMotorControl(bool status, EmuTime time)
{
	if (status != motorControl) {
		sync(time);
		motorControl = status;
		updateLoadingState(time);
	}
}

int16_t CassettePlayer::readSample(EmuTime time)
{
	if (getState() == State::PLAY) {
		// playing
		sync(time);
		return isRolling() ? playImage->getSampleAt(tapePos) : int16_t(0);
	} else {
		// record or stop
		return 0;
	}
}

void CassettePlayer::setSignal(bool output, EmuTime time)
{
	sync(time);
	lastOutput = output;
}

void CassettePlayer::sync(EmuTime time)
{
	EmuDuration duration = time - prevSyncTime;
	prevSyncTime = time;

	updateTapePosition(duration, time);
	generateRecordOutput(duration);
}

void CassettePlayer::updateTapePosition(
	EmuDuration duration, EmuTime time)
{
	if (!isRolling() || (getState() != State::PLAY)) return;

	tapePos += duration;
	assert(tapePos <= playImage->getEndTime());

	// synchronize audio with actual tape position
	if (!syncScheduled) {
		// don't sync too often, this improves sound quality
		syncScheduled = true;
		syncAudioEmu.setSyncPoint(time + EmuDuration::sec(1));
	}
}

void CassettePlayer::generateRecordOutput(EmuDuration duration)
{
	if (!recordImage || !isRolling()) return;

	double out = lastOutput ? OUTPUT_AMP : -OUTPUT_AMP;
	double samples = duration.toDouble() * RECORD_FREQ;
	if (auto rest = 1.0 - partialInterval; rest <= samples) {
		// enough to fill next interval
		partialOut += out * rest;
		fillBuf(1, partialOut);
		samples -= rest;

		// fill complete intervals
		auto count = int(samples);
		if (count > 0) {
			fillBuf(count, out);
		}
		samples -= count;
		assert(samples < 1.0);

		// partial last interval
		partialOut = samples * out;
		partialInterval = samples;
	} else {
		assert(samples < 1.0);
		partialOut += samples * out;
		partialInterval += samples;
	}
	assert(partialInterval < 1.0);
}

void CassettePlayer::fillBuf(size_t length, double x)
{
	assert(recordImage);
	static constexpr double A = 252.0 / 256.0;

	double y = lastY + (x - lastX);

	while (length) {
		size_t len = std::min(length, buf.size() - sampCnt);
		repeat(len, [&] {
			buf[sampCnt++] = narrow<uint8_t>(int(y) + 128);
			y *= A;
		});
		length -= len;
		assert(sampCnt <= buf.size());
		if (sampCnt == buf.size()) {
			flushOutput();
		}
	}
	lastY = y;
	lastX = x;
}

void CassettePlayer::flushOutput()
{
	try {
		recordImage->write(subspan(buf, 0, sampCnt));
		sampCnt = 0;
		recordImage->flush(); // update wav header
	} catch (MSXException& e) {
		motherBoard.getMSXCliComm().printWarning(
			"Failed to write to tape: ", e.getMessage());
	}
}


zstring_view CassettePlayer::getName() const
{
	return getCassettePlayerName();
}

zstring_view CassettePlayer::getDescription() const
{
	return DESCRIPTION;
}

void CassettePlayer::plugHelper(Connector& conn, EmuTime time)
{
	sync(time);
	lastOutput = checked_cast<CassettePort&>(conn).lastOut();
}

void CassettePlayer::unplugHelper(EmuTime time)
{
	// note: may not throw exceptions
	setState(State::STOP, getImageName(), time); // keep current image
}


void CassettePlayer::generateChannels(std::span<float*> buffers, unsigned num)
{
	// Single channel device: replace content of buffers[0] (not add to it).
	assert(buffers.size() == 1);
	if ((getState() != State::PLAY) || !isRolling()) {
		buffers[0] = nullptr;
		return;
	}
	assert(buffers.size() == 1);
	playImage->fillBuffer(audioPos, buffers.first<1>(), num);
	audioPos += num;
}

float CassettePlayer::getAmplificationFactorImpl() const
{
	return playImage ? playImage->getAmplificationFactorImpl() : 1.0f;
}

void CassettePlayer::execEndOfTape(EmuTime time)
{
	// tape ended
	sync(time);
	assert(tapePos == playImage->getEndTime());
	motherBoard.getMSXCliComm().printWarning(
		"Tape end reached... stopping. "
		"You may need to insert another tape image "
		"that contains side B. (Or you used the wrong "
		"loading command.)");
	setState(State::STOP, getImageName(), time); // keep current image
}

void CassettePlayer::execSyncAudioEmu(EmuTime time)
{
	if (getState() == State::PLAY) {
		updateStream(time);
		sync(time);
		DynamicClock clk(EmuTime::zero());
		clk.setFreq(playImage->getFrequency());
		audioPos = clk.getTicksTill(tapePos);
	}
	syncScheduled = false;
}

static constexpr auto stateInfo = std::to_array<enum_string<CassettePlayer::State>>({
	{ "PLAY",   CassettePlayer::State::PLAY   },
	{ "RECORD", CassettePlayer::State::RECORD },
	{ "STOP",   CassettePlayer::State::STOP   },
});
SERIALIZE_ENUM(CassettePlayer::State, stateInfo);

// version 1: initial version
// version 2: added checksum
template<typename Archive>
void CassettePlayer::serialize(Archive& ar, unsigned version)
{
	if (recordImage) {
		// buf, sampCnt
		flushOutput();
	}

	ar.serialize("casImage", casImage);

	Sha1Sum oldChecksum;
	if constexpr (!Archive::IS_LOADER) {
		if (playImage) {
			oldChecksum = playImage->getSha1Sum();
		}
	}
	if (ar.versionAtLeast(version, 2)) {
		ar.serialize("checksum", oldChecksum);
	}

	if constexpr (Archive::IS_LOADER) {
		FilePool& filePool = motherBoard.getReactor().getFilePool();
		auto time = getCurrentTime();
		casImage.updateAfterLoadState();
		if (!oldChecksum.empty() &&
		    !FileOperations::exists(casImage.getResolved())) {
			auto [file, filename] = filePool.getFile(FileType::TAPE, oldChecksum);
			if (file.is_open()) {
				casImage.setResolved(filename);
			}
		}
		try {
			insertTape(casImage, time);
		} catch (MSXException&) {
			if (oldChecksum.empty()) {
				// It's OK if we cannot reinsert an empty
				// image. One likely scenario for this case is
				// the following:
				//  - cassetteplayer new myfile.wav
				//  - don't actually start saving to tape yet
				//  - create a savestate and load that state
				// Because myfile.wav contains no data yet, it
				// is deleted from the filesystem. So on a
				// loadstate it won't be found.
			} else {
				throw;
			}
		}

		if (playImage && !oldChecksum.empty()) {
			Sha1Sum newChecksum = playImage->getSha1Sum();
			if (oldChecksum != newChecksum) {
				motherBoard.getMSXCliComm().printWarning(
					"The content of the tape ",
					casImage.getResolved(),
					" has changed since the time this "
					"savestate was created. This might "
					"result in emulation problems.");
			}
		}
	}

	// only for RECORD
	//double lastX;
	//double lastY;
	//double partialOut;
	//double partialInterval;
	//std::unique_ptr<WavWriter> recordImage;

	ar.serialize("tapePos",      tapePos,
	             "prevSyncTime", prevSyncTime,
	             "audioPos",     audioPos,
	             "state",        state,
	             "lastOutput",   lastOutput,
	             "motor",        motor,
	             "motorControl", motorControl);

	if constexpr (Archive::IS_LOADER) {
		auto time = getCurrentTime();
		if (playImage && (tapePos > playImage->getEndTime())) {
			tapePos = playImage->getEndTime();
			motherBoard.getMSXCliComm().printWarning("Tape position "
				"beyond tape end! Setting tape position to end. "
				"This can happen if you load a replay from an "
				"older openMSX version with a different CAS-to-WAV "
				"baud rate or when the tape image has been changed "
				"compared to when the replay was created.");
		}
		if (state == State::RECORD) {
			// TODO we don't support savestates in RECORD mode yet
			motherBoard.getMSXCliComm().printWarning(
				"Restoring a state where the MSX was saving to "
				"tape is not yet supported. Emulation will "
				"continue without actually saving.");
			setState(State::STOP, getImageName(), time);
		}
		if (!playImage && (state == State::PLAY)) {
			// This should only happen for manually edited
			// savestates, though we shouldn't crash on it.
			setState(State::STOP, getImageName(), time);
		}
		sync(time);
		updateLoadingState(time);
	}
}
INSTANTIATE_SERIALIZE_METHODS(CassettePlayer);
REGISTER_POLYMORPHIC_INITIALIZER(Pluggable, CassettePlayer, "CassettePlayer");

} // namespace openmsx
