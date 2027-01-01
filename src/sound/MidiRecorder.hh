// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef MIDIRECORDER_HH
#define MIDIRECORDER_HH

#include "Clock.hh"
#include "EmuTime.hh"
#include "MidiConvert.hh"
#include "SoundChipTracker.hh"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace openmsx {

class MSXMotherBoard;
class MidiRecordCmd;

/** Records the sound chip activity of the emulated MSX into Standard MIDI
  * File(s) (format 1, one track per chip channel).
  *
  * Supported chips: PSG (AY-3-8910/YM2149), SCC/SCC+ and MSX-Music (YM2413).
  *
  * The chips are only observed while recording (see SoundChipTracker).
  *
  * While recording, only the writes to the chip registers (together with their
  * exact emulation time) are logged. The conversion to MIDI events is done
  * offline when the recording is stopped, so it can look ahead and filter
  * (vibrato -> pitch bend, short glitches, ...).
  *
  * MIDI channels are assigned at the end to the voices that were actually
  * used. If more than 15 melodic voices were used, the result is split in two
  * files: PSG (+SCC) in the first and MSX-Music in the second.
  */
class MidiRecorder final : private SoundChipTracker
{
public:
	static constexpr std::string_view MIDI_DIR = "midi";
	static constexpr std::string_view MIDI_EXTENSION = ".mid";

	using Chip = SoundChipTracker::Chip;

	/** FULL: as close to the chips as possible (repeated notes, flutter,
	  * vibrato as pitch bend). SIMPLE: fewer, longer notes, easier to edit. */
	enum class Detail : uint8_t { FULL, SIMPLE };

	struct Result {
		size_t notes = 0;
		size_t drums = 0;
		double seconds = 0.0;
		std::string filename;
		std::string filename2; // only filled when the result was split
	};

public:
	explicit MidiRecorder(MSXMotherBoard& motherBoard);
	~MidiRecorder();

	MidiRecorder(const MidiRecorder&) = delete;
	MidiRecorder& operator=(const MidiRecorder&) = delete;

	/** Channel volume (MIDI CC#7, 0..127) of the voices of a chip. */
	void setVolume(Chip chip, uint8_t value) {
		volumes[unsigned(chip)] = value;
	}
	[[nodiscard]] uint8_t getVolume(Chip chip) const { return volumes[unsigned(chip)]; }

	/** Write arpeggios (fast cycles through a few pitches) as chords. */
	void setArpeggioChords(bool value) { arpeggioChords = value; }
	[[nodiscard]] bool getArpeggioChords() const { return arpeggioChords; }

	/** Detect drums made with a fast falling tone (runs of short descending
	  * notes) and write them as drum hits instead of notes. */
	void setDetectPercussion(bool value) { detectPercussion = value; }
	[[nodiscard]] bool getDetectPercussion() const { return detectPercussion; }

	void setDetail(Detail value) { detail = value; }
	[[nodiscard]] Detail getDetail() const { return detail; }

	[[nodiscard]] bool isRecording() const { return recording; }
	[[nodiscard]] const std::string& getFilename() const { return filename; }

	/** Start recording to the given file. Throws on error. */
	void start(const std::string& file, EmuTime time);
	/** Stop recording and write the MIDI file(s). Throws on error. */
	Result stop(EmuTime time);

private:
	struct LogEntry {
		uint32_t tick; // MIDI ticks since the start of the recording
		uint8_t chip;
		uint8_t reg;
		uint8_t value;
	};
	// SoundChipTracker
	void psgRegWrite(unsigned id, unsigned reg, uint8_t value, EmuTime time) override {
		log(uint8_t(id), uint8_t(reg), value, time);
	}
	void sccRegWrite(unsigned id, unsigned reg, uint8_t value, EmuTime time) override {
		log(uint8_t(id), uint8_t(reg), value, time);
	}
	void opllRegWrite(unsigned id, unsigned reg, uint8_t value, EmuTime time) override {
		log(uint8_t(id), uint8_t(reg), value, time);
	}

	void log(uint8_t id, uint8_t reg, uint8_t value, EmuTime time);
	[[nodiscard]] Result convertAndWrite(EmuTime endTime);

private:
	std::vector<LogEntry> entries;
	std::string filename;
	Clock<midi::TICKS_PER_SECOND> tickClock{EmuTime::zero()}; // from the start of the recording
	std::unique_ptr<MidiRecordCmd> command;
	std::array<uint8_t, 3> volumes = midi::DEFAULT_CHANNEL_VOLUME;
	bool recording = false; // also: observing the chips and the mixer
	bool arpeggioChords = true;
	bool detectPercussion = false;
	Detail detail = Detail::FULL;
};

} // namespace openmsx

#endif
