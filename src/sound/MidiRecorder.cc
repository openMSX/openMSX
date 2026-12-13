#include "MidiRecorder.hh"

#include "MidiConvert.hh"

#include "Clock.hh"
#include "Command.hh"
#include "CommandException.hh"
#include "FileContext.hh"
#include "FileOperations.hh"
#include "MSXMotherBoard.hh"
#include "TclObject.hh"

#include "scope_exit.hh"
#include "strCat.hh"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <deque>
#include <fstream>
#include <optional>
#include <string_view>

namespace openmsx {

using namespace midi;

namespace {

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
// MidiRecorder
// ---------------------------------------------------------------------------

MidiRecorder::MidiRecorder(MSXMotherBoard& motherBoard_)
	: SoundChipTracker(motherBoard_)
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
	startTracking();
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
		stopTracking();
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
	auto chipInfos = getChips();
	size_t numPsg = 0, numScc = 0, numOpll = 0;
	for (const auto& c : chipInfos) {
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
		for (unsigned id = 0; id < chipInfos.size(); ++id) {
			if (chipInfos[id].kind != kind) continue;
			// Gather the log entries of this chip (chronological already).
			std::vector<const LogEntry*> list;
			for (const auto& e : entries) {
				if (e.chip == id) list.push_back(&e);
			}
			if (list.empty()) continue;

			if (chipInfos[id].kind == Chip::PSG) {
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

				PsgConverter psg(chipInfos[id].clock, detail == Detail::FULL);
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
			} else if (chipInfos[id].kind == Chip::SCC) {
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
				SccConverter scc(chipInfos[id].clock, detail == Detail::FULL);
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
