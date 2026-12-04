#include "MidiRecorder.hh"

#include "MidiConvert.hh"

#include "AY8910.hh"
#include "Command.hh"
#include "CommandException.hh"
#include "FileContext.hh"
#include "FileOperations.hh"
#include "MSXMixer.hh"
#include "MSXMotherBoard.hh"
#include "SCC.hh"
#include "TclObject.hh"
#include "YM2413.hh"

#include "strCat.hh"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <fstream>
#include <optional>
#include <type_traits>

namespace openmsx {

namespace {

// SCC registers (SCC+ layout, see SCC.hh): 0x00..0xAF, plus the deformation
// register.
constexpr unsigned SCC_NUM_REGS = 0xB0;
constexpr unsigned DEFORM_REG = midi::SccConverter::DEFORM_REG;

void writeMidiFile(const std::string& filename,
                   const std::vector<const midi::Track*>& tracks, uint32_t endTick)
{
	auto out = midi::buildMidiFile(tracks, endTick);
	std::ofstream file;
	FileOperations::openOfStream(file, filename, std::ios::binary | std::ios::trunc);
	if (!file) throw CommandException("Cannot write to ", filename);
	file.write(out.data(), std::streamsize(out.size()));
	if (!file) throw CommandException("Error writing ", filename);
}

} // namespace

using namespace midi;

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
		checkNumArgs(tokens, AtLeast{2}, "subcommand ?filename?");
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
				auto v = tokens[2].getString();
				if (v == "on") recorder.setArpeggioChords(true);
				else if (v == "off") recorder.setArpeggioChords(false);
				else throw CommandException("Expected on or off, got: ", v);
			}
			result = recorder.getArpeggioChords() ? "on" : "off";
		} else if (sub == "percussion") {
			checkNumArgs(tokens, Between{2, 3}, "percussion ?on|off?");
			if (tokens.size() == 3) {
				auto v = tokens[2].getString();
				if (v == "on") recorder.setDetectPercussion(true);
				else if (v == "off") recorder.setDetectPercussion(false);
				else throw CommandException("Expected on or off, got: ", v);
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
				recorder.setVolume(chip, uint8_t(v), motherBoard.getCurrentTime());
			}
			result = int(recorder.getVolume(chip));
		} else if (sub == "live") {
			checkNumArgs(tokens, Between{2, 3}, "live ?raw|clean?");
			if (tokens.size() == 3) {
				auto v = tokens[2].getString();
				if (v == "raw") recorder.setLiveMode(MidiRecorder::LiveMode::RAW);
				else if (v == "clean") recorder.setLiveMode(MidiRecorder::LiveMode::CLEAN);
				else throw CommandException("Expected raw or clean, got: ", v);
			}
			result = (recorder.getLiveMode() == MidiRecorder::LiveMode::RAW) ? "raw" : "clean";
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
		return "midi_record start ?filename?  start recording PSG and MSX-Music as a MIDI file\n"
		       "                              (without filename: next free openmsx0001.mid)\n"
		       "midi_record stop               stop recording and write the file(s)\n"
		       "midi_record toggle             start (automatic name) or stop\n"
		       "midi_record status             show whether a recording is active\n"
		       "midi_record detail ?full|simple?  full (default): as close to the chips as possible;\n"
		       "                              simple: fewer, longer notes (no repeated notes, no\n"
		       "                              pitch bend, no notes under 60 ms, arpeggios as chords)\n"
		       "midi_record percussion ?on|off?  detect drums made with a fast falling tone and\n"
		       "                              write them as drum hits (default: off, plain notes)\n"
		       "midi_record volume psg|scc|opll ?0-127?  channel volume (CC#7) of the voices of a\n"
		       "                              chip, to balance them (defaults 85, 85, 100)\n"
		       "midi_record live ?raw|clean?  real-time output of the MIDI Tap: raw (default) sends\n"
		       "                              every note at once; clean sends it 0.3 s late, without\n"
		       "                              glitches and with arpeggios as chords (if arpeggio is on)\n"
		       "midi_record arpeggio ?on|off?  write arpeggios as chords (on, default) or as\n"
		       "                              fast single notes (off)\n";
	}

	void tabCompletion(std::vector<std::string>& tokens) const override
	{
		if (tokens.size() == 2) {
			completeString(tokens, std::array<std::string_view, 9>{"start", "stop", "toggle", "status", "arpeggio", "detail", "percussion", "volume", "live"});
		} else if (tokens.size() == 3 && tokens[1] == "percussion") {
			completeString(tokens, std::array<std::string_view, 2>{"on", "off"});
		} else if (tokens.size() == 3 && tokens[1] == "volume") {
			completeString(tokens, std::array<std::string_view, 3>{"psg", "scc", "opll"});
		} else if (tokens.size() == 3 && tokens[1] == "live") {
			completeString(tokens, std::array<std::string_view, 2>{"raw", "clean"});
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
// MidiRecorder
// ---------------------------------------------------------------------------

// ---------------------------------------------------------------------------
// Observers of the chips
// ---------------------------------------------------------------------------

class MidiRecorder::ChipObserver
{
public:
	ChipObserver(const ChipObserver&) = delete;
	ChipObserver& operator=(const ChipObserver&) = delete;
	virtual ~ChipObserver() = default;
	/** Stop observing the chip (if it still exists). */
	virtual void detach() = 0;

	[[nodiscard]] unsigned getId() const { return id; }

protected:
	ChipObserver(MidiRecorder& recorder_, unsigned id_)
		: recorder(recorder_), id(id_) {}

protected:
	MidiRecorder& recorder;
	unsigned id; // in MidiRecorder::chips
};

// The observers of the three chips have the same form.
template<typename Chip>
using RegWriteObserver = Observer<Chip, uint8_t /*reg*/, uint8_t /*value*/, EmuTime /*time*/>;
static_assert(std::is_same_v<RegWriteObserver<AY8910>, AY8910RegWriteObserver>);
static_assert(std::is_same_v<RegWriteObserver<SCC>,    SCCRegWriteObserver>);
static_assert(std::is_same_v<RegWriteObserver<YM2413>, YM2413RegWriteObserver>);

template<typename Chip>
class MidiRecorder::ChipObserverImpl final : public ChipObserver
                                           , private RegWriteObserver<Chip>
{
public:
	ChipObserverImpl(MidiRecorder& recorder_, unsigned id_, Chip& chip_)
		: ChipObserver(recorder_, id_), chip(&chip_)
	{
		chip->attach(*this);
	}
	~ChipObserverImpl() override { detach(); }

	void detach() override
	{
		if (!chip) return;
		chip->detach(*this);
		chip = nullptr;
	}

private:
	// RegWriteObserver<Chip>
	void update(const Chip& c, uint8_t reg, uint8_t value, EmuTime time) noexcept override
	{
		if constexpr (std::is_same_v<Chip, AY8910>) {
			recorder.psgWrite(id, reg, value, c.getClockFrequency(), time);
		} else if constexpr (std::is_same_v<Chip, SCC>) {
			recorder.sccWriteReg(id, reg, value, time);
		} else {
			static_assert(std::is_same_v<Chip, YM2413>);
			if (reg < 0x40) recorder.opllWriteReg(id, reg, value, time);
		}
	}
	void subjectDeleted(const Chip& /*c*/) override
	{
		// The chip is already (mostly) destructed, all we can do is detach.
		detach();
		recorder.chipRemoved(*this); // deletes 'this'
	}

	Chip* chip;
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
	if (attached) detachAll();
}

void MidiRecorder::updateActive()
{
	bool wanted = recording || !listeners.empty();
	if (wanted == attached) return;
	attached = wanted;
	if (wanted) {
		attachAll();
	} else {
		detachAll();
	}
}

void MidiRecorder::attachAll()
{
	auto& mixer = motherBoard.getMSXMixer();
	mixer.attach(*this);
	// copy: addChip() doesn't change the list, but be safe
	std::vector<SoundDevice*> devices;
	for (const auto& info : mixer.getDeviceInfos()) devices.push_back(info.device);
	for (auto* device : devices) addChip(*device, true);
}

void MidiRecorder::detachAll()
{
	chipObservers.clear(); // detaches from the chips
	chips.clear();
	motherBoard.getMSXMixer().detach(*this);
}

void MidiRecorder::addChip(SoundDevice& device, bool sync)
{
	auto time = motherBoard.getCurrentTime();
	if (auto* psg = dynamic_cast<AY8910*>(&device)) {
		auto id = registerChip(Chip::PSG);
		chipObservers.push_back(std::make_unique<ChipObserverImpl<AY8910>>(*this, id, *psg));
		if (sync) {
			auto& s = chips[id];
			for (unsigned r = 0; r < 14; ++r) s.regs[r] = psg->peekRegister(r, time);
			s.clock = psg->getClockFrequency();
		}
	} else if (auto* scc = dynamic_cast<SCC*>(&device)) {
		auto id = registerChip(Chip::SCC);
		chipObservers.push_back(std::make_unique<ChipObserverImpl<SCC>>(*this, id, *scc));
		if (sync) {
			auto& s = chips[id];
			for (unsigned r = 0; r < SCC_NUM_REGS; ++r) s.regs[r] = scc->debugRead(r, time);
			s.regs[DEFORM_REG] = scc->debugRead(DEFORM_REG, time);
		}
	} else if (auto* opll = dynamic_cast<YM2413*>(&device)) {
		auto id = registerChip(Chip::OPLL);
		chipObservers.push_back(std::make_unique<ChipObserverImpl<YM2413>>(*this, id, *opll));
		if (sync) {
			auto regs = opll->peekRegs();
			std::ranges::copy(regs, chips[id].regs.begin());
		}
	}
}

void MidiRecorder::update(const MSXMixer& /*mixer*/, SoundDevice& device, bool added) noexcept
{
	// A removed chip is handled in ChipObserverImpl::subjectDeleted().
	if (!added) return;
	// A sound device that is being constructed: don't touch its registers.
	try {
		addChip(device, false);
	} catch (...) {
		assert(false && "MidiRecorder::addChip() shouldn't throw");
	}
}

void MidiRecorder::subjectDeleted(const MSXMixer& /*mixer*/)
{
	// The mixer lives as long as the machine, so this is not expected;
	// don't use it anymore.
	assert(false);
}

void MidiRecorder::chipRemoved(ChipObserver& observer)
{
	unregisterChip(observer.getId());
	std::erase_if(chipObservers, [&](const auto& o) { return o.get() == &observer; });
}

unsigned MidiRecorder::registerChip(Chip kind)
{
	// Take the id of a removed chip of the same kind (if a recording is
	// active its voices continue in the same tracks), so the ids stay small.
	auto it = std::ranges::find_if(chips, [&](const ChipState& c) {
		return !c.alive && c.kind == kind;
	});
	if (it == chips.end()) it = chips.insert(chips.end(), ChipState{});
	*it = ChipState{};
	it->kind = kind;
	it->clock = (kind == Chip::PSG) ? 1789772.0f : float(OPLL_CLOCK); // OPLL and SCC
	return unsigned(it - chips.begin());
}

void MidiRecorder::unregisterChip(unsigned id)
{
	// Silence it first: for a recording that is active and for the listeners
	// the notes of a chip that is taken away must end.
	auto time = motherBoard.getCurrentTime();
	switch (chips[id].kind) {
	case Chip::PSG:
		for (unsigned r = 8; r <= 10; ++r) {
			psgWrite(id, r, 0, chips[id].clock, time);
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
	chips[id].regs.fill(0);
	chips[id].alive = false;
}

void MidiRecorder::log(unsigned id, unsigned reg, uint8_t value, float clock,
                       EmuTime time)
{
	double t = (time - startTime).toDouble();
	entries.push_back({t, clock, uint8_t(id), uint8_t(reg), value});
}

void MidiRecorder::start(const std::string& file, EmuTime time)
{
	if (recording) {
		throw CommandException("Already recording to ", filename);
	}
	// Check early that the file can be created.
	{
		std::ofstream test;
		FileOperations::openOfStream(test, file, std::ios::binary | std::ios::app);
		if (!test) throw CommandException("Cannot write to ", file);
	}
	filename = file;
	startTime = time;
	entries.clear();
	recording = true;
	updateActive(); // this takes over the register values of the chips
	// Initial register state
	for (size_t i = 0; i < chips.size(); ++i) {
		const auto& s = chips[i];
		if (!s.alive) continue;
		unsigned num = (s.kind == Chip::PSG) ? 14 : (s.kind == Chip::SCC) ? SCC_NUM_REGS : 0x39;
		auto add = [&](unsigned r) {
			entries.push_back({0.0, s.clock, uint8_t(i), uint8_t(r), s.regs[r]});
		};
		// the SCC deformation register first: it decides how the
		// frequencies that follow count
		if (s.kind == Chip::SCC) add(DEFORM_REG);
		for (unsigned r = 0; r < num; ++r) add(r);
	}
}

MidiRecorder::Result MidiRecorder::stop(EmuTime time)
{
	if (!recording) throw CommandException("Not recording.");
	recording = false;
	// stop observing the chips (when also nobody else needs that), but only
	// after the conversion: it needs the list of chips
	struct Deactivate {
		MidiRecorder& recorder;
		~Deactivate() { recorder.updateActive(); }
	} deactivate{*this};
	double duration = (time - startTime).toDouble();
	auto result = convertAndWrite(duration);
	entries.clear();
	entries.shrink_to_fit();
	return result;
}

MidiRecorder::Result MidiRecorder::convertAndWrite(double duration)
{
	Result result;
	result.filename = filename;
	result.seconds = std::round(duration * 100.0) / 100.0;
	uint32_t endTick = toTick(duration);
	uint64_t steps = uint64_t(duration / GRID_SECONDS) + 1;

	std::vector<Track> tracks;
	tracks.reserve(64); // keep references stable while converting

	using Group = Track::Group;
	size_t numPsg = 0, numScc = 0, numOpll = 0;
	for (const auto& c : chips) {
		(c.kind == Chip::PSG ? numPsg : c.kind == Chip::SCC ? numScc : numOpll)++;
	}
	size_t psgIndex = 0, sccIndex = 0, opllIndex = 0;

	// PSG first, then MSX-Music, so the channel order is always the same.
	for (auto kind : {Chip::PSG, Chip::SCC, Chip::OPLL})
	for (unsigned id = 0; id < chips.size(); ++id) {
		if (chips[id].kind != kind) continue;
		// Gather the log entries of this chip (chronological already).
		std::vector<const LogEntry*> list;
		for (const auto& e : entries) {
			if (e.chip == id) list.push_back(&e);
		}
		if (list.empty()) continue;
		size_t idx = 0;
		float clock = list.front()->clock;

		if (chips[id].kind == Chip::PSG) {
			// ------------------------------------------------ PSG ----
			auto suffix = (numPsg > 1) ? strCat(++psgIndex) : std::string();
			const std::array<std::string, 3> voiceNames = {"A", "B", "C"};
			std::array<Track*, 3> tt = {};
			for (unsigned v = 0; v < 3; ++v) {
				tracks.emplace_back(strCat("PSG", suffix, " ", voiceNames[v]),
				                    Group::PSG_SCC, true);
				tracks.back().setup(PROGRAM_SQUARE_LEAD,
				                    uint8_t(v == 0 ? 40 : v == 1 ? 64 : 88),
				                    volumes[unsigned(Chip::PSG)]);
				tt[v] = &tracks.back();
			}
			tracks.emplace_back(strCat("PSG", suffix, " noise"), Group::PSG_SCC, false);
			Track* drumTrack = &tracks.back();

			PsgConverter psg(detail == Detail::FULL);
			for (uint64_t n = 0; n <= steps; ++n) {
				double g = double(n) * GRID_SECONDS;
				uint32_t tick = std::min(toTick(g), endTick);

				while (idx < list.size() && list[idx]->time <= g) {
					const auto& e = *list[idx++];
					clock = e.clock;
					psg.write(e.reg, e.value, e.time);
				}
				psg.step(g, tick, clock, tt, *drumTrack);
			}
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
				tracks.back().setup(PROGRAM_SQUARE_LEAD, 64, volumes[unsigned(Chip::SCC)]);
				tt[c] = &tracks.back();
			}
			Track* sccDrums = nullptr;
			if (detectPercussion) {
				tracks.emplace_back(strCat("SCC ", suffix, "drums"), Group::PSG_SCC, false);
				sccDrums = &tracks.back();
			}
			SccConverter scc(detail == Detail::FULL);
			for (uint64_t n = 0; n <= steps; ++n) {
				double g = double(n) * GRID_SECONDS;
				uint32_t tick = std::min(toTick(g), endTick);

				while (idx < list.size() && list[idx]->time <= g) {
					const auto& e = *list[idx++];
					scc.write(e.reg, e.value);
				}
				scc.step(tick, clock, tt);
			}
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
				tracks.back().setup(OPLL_PROGRAMS[0], 64, volumes[unsigned(Chip::OPLL)]);
				tt[c] = &tracks.back();
			}
			tracks.emplace_back(strCat("MSX-Music ", suffix, "rhythm"),
			                    Group::MSX_MUSIC, false);
			Track* drumTrack = &tracks.back();

			OpllConverter opll(detail == Detail::FULL);
			for (uint64_t n = 0; n <= steps; ++n) {
				double g = double(n) * GRID_SECONDS;
				uint32_t tick = std::min(toTick(g), endTick);

				while (idx < list.size() && list[idx]->time <= g) {
					const auto& e = *list[idx++];
					opll.write(e.reg, e.value);
				}
				opll.step(tick, tt, *drumTrack);
			}
			opll.finish(endTick, tt, *drumTrack);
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
	size_t melodic[2] = {0, 0};
	for (const auto& t : tracks) {
		if (t.used == 0) continue;
		if (t.melodic) ++melodic[size_t(t.group)];
		(t.melodic ? result.notes : result.drums) += t.used;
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
				if (next >= MELODIC_CHANNELS) continue; // too many voices
				t.channel = int(next >= DRUM_CHANNEL ? next + 1 : next);
				++next;
			} else {
				t.channel = DRUM_CHANNEL;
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
