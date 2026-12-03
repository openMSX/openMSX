#include "MidiRecorder.hh"

#include "MidiConvert.hh"

#include "AY8910.hh"
#include "Clock.hh"
#include "Command.hh"
#include "CommandException.hh"
#include "FileContext.hh"
#include "FileOperations.hh"
#include "MSXMixer.hh"
#include "MSXMotherBoard.hh"
#include "SCC.hh"
#include "Subject.hh"
#include "TclObject.hh"
#include "YM2413.hh"

#include "scope_exit.hh"
#include "strCat.hh"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <deque>
#include <fstream>
#include <optional>
#include <string_view>
#include <type_traits>

namespace openmsx {

using namespace midi;

namespace {

// SCC registers (SCC+ layout, see SCC.hh): 0x00..0xAF, plus the deformation
// register.
constexpr unsigned SCC_NUM_REGS = 0xB0;
constexpr unsigned DEFORM_REG = SccConverter::DEFORM_REG;
// The registers that hold the state of the chips: PSG 0..13 (14 and 15 are
// I/O ports), YM2413 0x00..0x38.
constexpr unsigned PSG_NUM_REGS = 14;
constexpr unsigned OPLL_NUM_REGS = 0x39;
// The YM2413 has a fixed clock (the converter does not need it).
constexpr float OPLL_CLOCK = 3579545.0f;
// The pan position (CC#10) of the three PSG voices.
constexpr std::array<uint8_t, 3> PSG_PAN = {40, 64, 88};
constexpr uint8_t TRACK_PAN_CENTER = 64;

void writeMidiFile(const std::string& filename,
                   std::span<const Track* const> tracks, uint32_t endTick)
{
	auto out = buildMidiFile(tracks, endTick);
	std::ofstream file;
	FileOperations::openOfStream(file, filename, std::ios::binary | std::ios::trunc);
	if (!file) throw CommandException("Cannot write to ", filename);
	file.write(out.data(), std::streamsize(out.size()));
	if (!file) throw CommandException("Error writing ", filename);
}

} // namespace

// ---------------------------------------------------------------------------
// The Tcl command
// ---------------------------------------------------------------------------

class MidiRecordCmd final : public Command
{
public:
	MidiRecordCmd(MSXMotherBoard& motherBoard_, MidiRecorder& recorder_)
		: Command(motherBoard_.getCommandController(), "midi_record")
		, motherBoard(motherBoard_)
		, recorder(recorder_) {}

	void execute(std::span<const TclObject> tokens, TclObject& result) override
	{
		checkNumArgs(tokens, AtLeast{2}, "subcommand ?arg ...?");
		auto sub = tokens[1].getString();
		auto startRecording = [&](std::string_view arg) {
			auto file = FileOperations::parseCommandFileArgument(
				arg, MidiRecorder::MIDI_DIR, "openmsx",
				MidiRecorder::MIDI_EXTENSION);
			recorder.start(file, motherBoard.getCurrentTime());
			return file;
		};
		if (sub == "start") {
			checkNumArgs(tokens, Between{2, 3}, "start ?filename?");
			std::string_view arg = (tokens.size() == 3) ? tokens[2].getString()
			                                          : std::string_view{};
			result = strCat("Recording to MIDI file ", startRecording(arg));
		} else if (sub == "toggle") {
			if (recorder.isRecording()) {
				result = stopMessage(recorder.stop(motherBoard.getCurrentTime()));
			} else {
				result = strCat("Recording to MIDI file ", startRecording({}));
			}
		} else if (sub == "stop") {
			result = stopMessage(recorder.stop(motherBoard.getCurrentTime()));
		} else if (sub == "arpeggio") {
			checkNumArgs(tokens, Between{2, 3}, "arpeggio ?on|off?");
			if (tokens.size() == 3) {
				recorder.setArpeggioChords(tokens[2].getBoolean(getInterpreter()));
			}
			result = recorder.getArpeggioChords() ? "on" : "off";
		} else if (sub == "percussion") {
			checkNumArgs(tokens, Between{2, 3}, "percussion ?on|off?");
			if (tokens.size() == 3) {
				recorder.setDetectPercussion(tokens[2].getBoolean(getInterpreter()));
			}
			result = recorder.getDetectPercussion() ? "on" : "off";
		} else if (sub == "volume") {
			checkNumArgs(tokens, Between{3, 4}, "volume psg|scc|opll ?0-127?");
			auto chipName = tokens[2].getString();
			MidiRecorder::Chip chip;
			if (chipName == "psg") chip = MidiRecorder::Chip::PSG;
			else if (chipName == "scc") chip = MidiRecorder::Chip::SCC;
			else if (chipName == "opll" || chipName == "msx-music") chip = MidiRecorder::Chip::OPLL;
			else throw CommandException("Expected psg, scc or opll, got: ", chipName);
			if (tokens.size() == 4) {
				auto v = tokens[3].getInt(getInterpreter());
				if (v < 0 || v > 127) throw CommandException("Volume must be 0..127");
				recorder.setVolume(chip, uint8_t(v));
			}
			result = int(recorder.getVolume(chip));
		} else if (sub == "detail") {
			checkNumArgs(tokens, Between{2, 3}, "detail ?full|simple?");
			if (tokens.size() == 3) {
				auto v = tokens[2].getString();
				if (v == "full") recorder.setDetail(MidiRecorder::Detail::FULL);
				else if (v == "simple") recorder.setDetail(MidiRecorder::Detail::SIMPLE);
				else throw CommandException("Expected full or simple, got: ", v);
			}
			result = (recorder.getDetail() == MidiRecorder::Detail::FULL) ? "full" : "simple";
		} else if (sub == "status") {
			result = recorder.isRecording()
			       ? strCat("recording to ", recorder.getFilename())
			       : std::string("idle");
		} else {
			throw CommandException("Unknown subcommand: ", sub);
		}
	}

	[[nodiscard]] std::string help(std::span<const TclObject> /*tokens*/) const override
	{
		return "midi_record start ?filename?  start recording PSG, SCC and MSX-Music as a MIDI file\n"
		       "                              (without filename: next free openmsx0001.mid)\n"
		       "midi_record stop               stop recording and write the file(s)\n"
		       "midi_record toggle             start (automatic name) or stop\n"
		       "midi_record status             show whether a recording is active\n"
		       "midi_record detail ?full|simple?  full (default): as close to the chips as possible;\n"
		       "                              simple: fewer, longer notes (no repeated notes, no\n"
		       "                              pitch bend, no notes under 60 ms, arpeggios as chords)\n"
		       "midi_record percussion ?on|off?  detect drums made with a fast falling tone and\n"
		       "                              write them as drum hits (default: off, plain notes)\n"
		       "midi_record volume psg|scc|opll ?0-127?  volume of the voices of a chip in the MIDI\n"
		       "                              file, to balance the chips (defaults 85, 85, 100)\n"
		       "midi_record arpeggio ?on|off?  write arpeggios as chords (on, default) or as\n"
		       "                              fast single notes (off)\n";
	}

	void tabCompletion(std::vector<std::string>& tokens) const override
	{
		if (tokens.size() == 2) {
			completeString(tokens, std::array<std::string_view, 8>{"start", "stop", "toggle", "status", "arpeggio", "detail", "percussion", "volume"});
		} else if (tokens.size() == 3 && tokens[1] == "percussion") {
			completeString(tokens, std::array<std::string_view, 2>{"on", "off"});
		} else if (tokens.size() == 3 && tokens[1] == "volume") {
			completeString(tokens, std::array<std::string_view, 3>{"psg", "scc", "opll"});
		} else if (tokens.size() == 3 && tokens[1] == "detail") {
			completeString(tokens, std::array<std::string_view, 2>{"full", "simple"});
		} else if (tokens.size() == 3 && tokens[1] == "arpeggio") {
			completeString(tokens, std::array<std::string_view, 2>{"on", "off"});
		} else if (tokens.size() == 3 && tokens[1] == "start") {
			completeFileName(tokens, userFileContext());
		}
	}

private:
	static std::string stopMessage(const MidiRecorder::Result& r)
	{
		auto s = strCat("Saved ", r.filename);
		if (!r.filename2.empty()) strAppend(s, " and ", r.filename2);
		strAppend(s, ": ", r.notes, " notes, ", r.drums, " drum hits, ",
		          std::lround(r.seconds), " seconds");
		return s;
	}

	MSXMotherBoard& motherBoard;
	MidiRecorder& recorder;
};

// ---------------------------------------------------------------------------
// Observers of the chips
// ---------------------------------------------------------------------------

class MidiRecorder::ChipObserverBase
{
public:
	ChipObserverBase(const ChipObserverBase&) = delete;
	ChipObserverBase& operator=(const ChipObserverBase&) = delete;
	virtual ~ChipObserverBase() = default;

	[[nodiscard]] unsigned getId() const { return id; }

protected:
	ChipObserverBase(MidiRecorder& recorder_, unsigned id_)
		: recorder(recorder_), id(id_) {}

protected:
	MidiRecorder& recorder;
	unsigned id; // in MidiRecorder::chips
};

// The observers of the three chips have the same form.
template<typename Device>
using RegWriteObserver = Observer<Device, uint8_t /*reg*/, uint8_t /*value*/, EmuTime /*time*/>;
template<typename Device>
using RegWriteSubject = Subject<Device, uint8_t /*reg*/, uint8_t /*value*/, EmuTime /*time*/>;
static_assert(std::is_same_v<RegWriteObserver<AY8910>, AY8910RegWriteObserver>);
static_assert(std::is_same_v<RegWriteObserver<SCC>,    SCCRegWriteObserver>);
static_assert(std::is_same_v<RegWriteObserver<YM2413>, YM2413RegWriteObserver>);
static_assert(std::is_same_v<RegWriteSubject<AY8910>,  AY8910RegWriteSubject>);
static_assert(std::is_same_v<RegWriteSubject<SCC>,     SCCRegWriteSubject>);
static_assert(std::is_same_v<RegWriteSubject<YM2413>,  YM2413RegWriteSubject>);

template<typename Device>
class MidiRecorder::ChipObserver final : public ChipObserverBase
                                       , private RegWriteObserver<Device>
{
public:
	ChipObserver(MidiRecorder& recorder_, unsigned id_, Device& chip)
		: ChipObserverBase(recorder_, id_), subject(chip)
	{
		subject.attach(*this);
	}
	~ChipObserver() override
	{
		subject.detach(*this);
	}

private:
	// RegWriteObserver<Device>
	void update(const Device& /*chip*/, uint8_t reg, uint8_t value, EmuTime time) noexcept override
	{
		if constexpr (std::is_same_v<Device, AY8910>) {
			recorder.psgWriteReg(id, reg, value, time);
		} else if constexpr (std::is_same_v<Device, SCC>) {
			recorder.sccWriteReg(id, reg, value, time);
		} else {
			static_assert(std::is_same_v<Device, YM2413>);
			if (reg < 0x40) recorder.opllWriteReg(id, reg, value, time);
		}
	}
	void subjectDeleted(const Device& /*chip*/) override
	{
		// The chip is already (mostly) destructed: don't touch it, only its
		// Subject part (the destructor of 'this' detaches from it).
		recorder.chipRemoved(*this); // deletes 'this'
	}

private:
	// Only the Subject part of the chip: it still exists in subjectDeleted().
	RegWriteSubject<Device>& subject;
};

// ---------------------------------------------------------------------------
// MidiRecorder
// ---------------------------------------------------------------------------

MidiRecorder::MidiRecorder(MSXMotherBoard& motherBoard_)
	: motherBoard(motherBoard_)
	, command(std::make_unique<MidiRecordCmd>(motherBoard_, *this))
{
}

MidiRecorder::~MidiRecorder()
{
	if (recording) {
		try {
			stop(motherBoard.getCurrentTime());
		} catch (...) {
			// ignore, nothing sensible to do in a destructor
		}
	}
}

void MidiRecorder::attachAll()
{
	auto& mixer = motherBoard.getMSXMixer();
	mixer.attach(*this);
	for (const auto& info : mixer.getDeviceInfos()) addChip(*info.device);
}

void MidiRecorder::detachAll()
{
	chipObservers.clear(); // detaches from the chips
	chips.clear();
	motherBoard.getMSXMixer().detach(*this);
}

void MidiRecorder::addChip(SoundDevice& device)
{
	// This is also called for a chip that is being constructed (from
	// registerSound()). AY8910, SCC and YM2413 call registerSound() at the end
	// of their constructor, when the registers and the clock are already set.
	auto time = motherBoard.getCurrentTime();
	if (auto* psg = dynamic_cast<AY8910*>(&device)) {
		auto id = registerChip(Chip::PSG, psg->getClockFrequency());
		chipObservers.push_back(std::make_unique<ChipObserver<AY8910>>(*this, id, *psg));
		for (unsigned r = 0; r < PSG_NUM_REGS; ++r) {
			log(uint8_t(id), uint8_t(r), psg->peekRegister(r, time), time);
		}
	} else if (auto* scc = dynamic_cast<SCC*>(&device)) {
		auto id = registerChip(Chip::SCC, SCC_CLOCK);
		chipObservers.push_back(std::make_unique<ChipObserver<SCC>>(*this, id, *scc));
		// the deformation register first: it decides how the
		// frequencies that follow count
		log(uint8_t(id), uint8_t(DEFORM_REG), scc->debugRead(DEFORM_REG, time), time);
		for (unsigned r = 0; r < SCC_NUM_REGS; ++r) {
			log(uint8_t(id), uint8_t(r), scc->debugRead(r, time), time);
		}
	} else if (auto* opll = dynamic_cast<YM2413*>(&device)) {
		auto id = registerChip(Chip::OPLL, OPLL_CLOCK);
		chipObservers.push_back(std::make_unique<ChipObserver<YM2413>>(*this, id, *opll));
		auto regs = opll->peekRegs();
		for (unsigned r = 0; r < OPLL_NUM_REGS; ++r) {
			log(uint8_t(id), uint8_t(r), regs[r], time);
		}
	}
}

void MidiRecorder::update(const MSXMixer& /*mixer*/, SoundDevice& device, bool added) noexcept
{
	// A removed chip is handled in ChipObserver::subjectDeleted().
	if (added) addChip(device);
}

void MidiRecorder::subjectDeleted(const MSXMixer& /*mixer*/)
{
	// The mixer lives as long as the machine, so this is not expected;
	// don't use it anymore.
	assert(false);
}

void MidiRecorder::chipRemoved(ChipObserverBase& observer)
{
	unregisterChip(observer.getId());
	std::erase_if(chipObservers, [&](const auto& o) { return o.get() == &observer; });
}

unsigned MidiRecorder::registerChip(Chip kind, float clock)
{
	// Take the id of a removed chip of the same kind (if a recording is
	// active its voices continue in the same tracks), so the ids stay small.
	auto it = std::ranges::find_if(chips, [&](const ChipState& c) {
		return !c.alive && c.kind == kind;
	});
	ChipState state{.clock = clock, .kind = kind};
	if (it == chips.end()) {
		assert(chips.size() <= UINT8_MAX); // LogEntry::chip is 8 bits
		it = chips.insert(chips.end(), state);
	} else {
		*it = state;
	}
	return unsigned(it - chips.begin());
}

void MidiRecorder::unregisterChip(unsigned id)
{
	// Silence it first: for a recording that is active
	// the notes of a chip that is taken away must end.
	auto time = motherBoard.getCurrentTime();
	switch (chips[id].kind) {
	case Chip::PSG:
		for (unsigned r = 8; r <= 10; ++r) {
			psgWriteReg(id, r, 0, time);
		}
		break;
	case Chip::SCC:
		sccWriteReg(id, 0xAF, 0, time);
		break;
	case Chip::OPLL:
		opllWriteReg(id, 0x0E, 0, time);
		for (unsigned r = 0x20; r <= 0x28; ++r) opllWriteReg(id, r, 0, time);
		break;
	}
	chips[id].alive = false;
}

void MidiRecorder::log(uint8_t id, uint8_t reg, uint8_t value, EmuTime time)
{
	// Round up: a register write is seen by the grid points at or after it.
	entries.push_back({uint32_t(tickClock.getTicksTillUp(time)), id, reg, value});
}

void MidiRecorder::start(const std::string& file, EmuTime time)
{
	if (recording) {
		throw CommandException("Already recording to ", filename);
	}
	// Check early that the file can be created. Append: an existing file
	// must stay as it is until the recording is done.
	{
		std::ofstream test;
		FileOperations::openOfStream(test, file, std::ios::binary | std::ios::app);
		if (!test) throw CommandException("Cannot write to ", file);
	}
	filename = file;
	tickClock = Clock<TICKS_PER_SECOND>(time);
	entries.clear();
	recording = true;
	// This logs the register values of the chips as they are now.
	attachAll();
}

MidiRecorder::Result MidiRecorder::stop(EmuTime time)
{
	if (!recording) throw CommandException("Not recording.");
	recording = false;
	// Stop observing the chips, but only after the conversion: it needs the
	// list of chips.
	scope_exit cleanup([&] {
		entries.clear();
		entries.shrink_to_fit();
		detachAll();
	});
	return convertAndWrite(time);
}

MidiRecorder::Result MidiRecorder::convertAndWrite(EmuTime endTime)
{
	Result result;
	result.filename = filename;
	auto endTick = uint32_t(tickClock.getTicksTillUp(endTime));
	result.seconds = double(endTick) / TICKS_PER_SECOND;

	std::deque<Track> tracks; // emplace_back keeps the references valid

	using Group = Track::Group;
	size_t numPsg = 0, numScc = 0, numOpll = 0;
	for (const auto& c : chips) {
		(c.kind == Chip::PSG ? numPsg : c.kind == Chip::SCC ? numScc : numOpll)++;
	}
	size_t psgIndex = 0, sccIndex = 0, opllIndex = 0;

	// Replay the log of one chip: apply the register writes, and evaluate
	// the state on the grid.
	auto replay = [&](const std::vector<const LogEntry*>& list, auto&& write, auto&& step) {
		size_t idx = 0;
		for (uint32_t tick = 0; tick <= endTick; tick += GRID_TICKS) {
			while (idx < list.size() && list[idx]->tick <= tick) {
				write(*list[idx++]);
			}
			step(tick);
		}
	};

	// PSG first, then MSX-Music, so the channel order is always the same.
	for (auto kind : {Chip::PSG, Chip::SCC, Chip::OPLL}) {
		for (unsigned id = 0; id < chips.size(); ++id) {
			if (chips[id].kind != kind) continue;
			// Gather the log entries of this chip (chronological already).
			std::vector<const LogEntry*> list;
			for (const auto& e : entries) {
				if (e.chip == id) list.push_back(&e);
			}
			if (list.empty()) continue;

			if (chips[id].kind == Chip::PSG) {
				// ------------------------------------------------ PSG ----
				auto suffix = (numPsg > 1) ? strCat(++psgIndex) : std::string();
				static constexpr std::array<std::string_view, 3> voiceNames = {"A", "B", "C"};
				std::array<Track*, 3> tt = {};
				for (unsigned v = 0; v < 3; ++v) {
					tracks.emplace_back(strCat("PSG", suffix, " ", voiceNames[v]),
					                    Group::PSG_SCC, true);
					tracks.back().setup(PROGRAM_SQUARE_LEAD, PSG_PAN[v],
					                    volumes[unsigned(Chip::PSG)]);
					tt[v] = &tracks.back();
				}
				tracks.emplace_back(strCat("PSG", suffix, " noise"), Group::PSG_SCC, false);
				Track* drumTrack = &tracks.back();

				PsgConverter psg(chips[id].clock, detail == Detail::FULL);
				replay(list,
				       [&](const LogEntry& e) { psg.write(e.reg, e.value, e.tick); },
				       [&](uint32_t tick) { psg.step(tick, tt, *drumTrack); });
				psg.finish(endTick, tt, *drumTrack);
				if (detectPercussion) {
					for (unsigned v = 0; v < 3; ++v) {
						// Arpeggios first: their falling parts are not drums.
						collapseArpeggios(*tt[v]);
						sweepsToDrums(*tt[v], *drumTrack);
					}
				}
			} else if (chips[id].kind == Chip::SCC) {
				// ------------------------------------------------ SCC ----
				auto suffix = (numScc > 1) ? strCat(++sccIndex, " ") : std::string();
				std::array<Track*, 5> tt = {};
				for (unsigned c = 0; c < 5; ++c) {
					tracks.emplace_back(strCat("SCC ", suffix, c + 1), Group::PSG_SCC, true);
					tracks.back().setup(PROGRAM_SQUARE_LEAD, TRACK_PAN_CENTER, volumes[unsigned(Chip::SCC)]);
					tt[c] = &tracks.back();
				}
				Track* sccDrums = nullptr;
				if (detectPercussion) {
					tracks.emplace_back(strCat("SCC ", suffix, "drums"), Group::PSG_SCC, false);
					sccDrums = &tracks.back();
				}
				SccConverter scc(chips[id].clock, detail == Detail::FULL);
				replay(list,
				       [&](const LogEntry& e) { scc.write(e.reg, e.value); },
				       [&](uint32_t tick) { scc.step(tick, tt); });
				scc.finish(endTick, tt);
				if (sccDrums) {
					for (unsigned c = 0; c < 5; ++c) {
						collapseArpeggios(*tt[c]);
						sweepsToDrums(*tt[c], *sccDrums);
					}
				}
			} else {
				// ---------------------------------------------- OPLL ----
				auto suffix = (numOpll > 1) ? strCat(++opllIndex, " ") : std::string();
				std::array<Track*, 9> tt = {};
				for (unsigned c = 0; c < 9; ++c) {
					tracks.emplace_back(strCat("MSX-Music ", suffix, c + 1),
					                    Group::MSX_MUSIC, true);
					tracks.back().setup(PROGRAM_SQUARE_LEAD, TRACK_PAN_CENTER, volumes[unsigned(Chip::OPLL)]);
					tt[c] = &tracks.back();
				}
				tracks.emplace_back(strCat("MSX-Music ", suffix, "rhythm"),
				                    Group::MSX_MUSIC, false);
				Track* drumTrack = &tracks.back();

				OpllConverter opll(detail == Detail::FULL);
				replay(list,
				       [&](const LogEntry& e) { opll.write(e.reg, e.value); },
				       [&](uint32_t tick) { opll.step(tick, tt, *drumTrack); });
				opll.finish(endTick, tt, *drumTrack);
			}
		}
	}

	if (arpeggioChords || detail == Detail::SIMPLE) {
		for (auto& t : tracks) {
			if (t.melodic) collapseArpeggios(t);
		}
	}
	for (auto& t : tracks) {
		if (t.melodic) {
			dropShortNotes(t, detail == Detail::SIMPLE ? SIMPLE_MIN_NOTE_TICKS
			                                           : GLITCH_NOTE_TICKS);
		}
	}

	// ---- keep only the tracks that were used, assign MIDI channels ----
	std::array<size_t, 2> melodic = {0, 0};
	for (const auto& t : tracks) {
		if (t.used == 0) continue;
		if (t.melodic) ++melodic[size_t(t.group)];
	}
	bool split = melodic[0] > 0 && melodic[1] > 0 &&
	             melodic[0] + melodic[1] > MELODIC_CHANNELS;

	auto writeGroup = [&](std::optional<Group> only, const std::string& file) {
		std::vector<const Track*> out;
		size_t next = 0;
		for (auto& t : tracks) {
			if (t.used == 0) continue;
			if (only && t.group != *only) continue;
			if (t.melodic) {
				// A MIDI file has only 15 melodic channels. When a machine
				// has more voices, the other ones are left out.
				if (next >= MELODIC_CHANNELS) continue;
				t.channel = int(next >= DRUM_CHANNEL ? next + 1 : next);
				++next;
				result.notes += t.used;
			} else {
				t.channel = DRUM_CHANNEL;
				result.drums += t.used;
			}
			out.push_back(&t);
		}
		writeMidiFile(file, out, endTick);
	};

	if (!split) {
		writeGroup(std::nullopt, filename);
	} else {
		auto pos = filename.rfind(MidiRecorder::MIDI_EXTENSION);
		std::string second = (pos != std::string::npos && pos + MidiRecorder::MIDI_EXTENSION.size() == filename.size())
			? filename.substr(0, pos) + "-msxmusic" + std::string(MidiRecorder::MIDI_EXTENSION)
			: filename + "-msxmusic";
		writeGroup(Group::PSG_SCC, filename);
		writeGroup(Group::MSX_MUSIC, second);
		result.filename2 = second;
	}
	return result;
}

} // namespace openmsx
