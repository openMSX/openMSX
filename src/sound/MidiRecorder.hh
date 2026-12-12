#ifndef MIDIRECORDER_HH
#define MIDIRECORDER_HH

#include "Clock.hh"
#include "EmuTime.hh"
#include "MSXMixer.hh"
#include "MidiConvert.hh"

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
  * The chips do not know about this class: it observes them (see AY8910, SCC
  * and YM2413) and for chips that are added later it observes the MSXMixer.
  * It only does this while it is needed: while recording or while there is a
  * listener. Otherwise the chips have no observers and there is no overhead.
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
class MidiRecorder final : private SoundDeviceObserver
{
public:
	static constexpr std::string_view MIDI_DIR = "midi";
	static constexpr std::string_view MIDI_EXTENSION = ".mid";

	enum class Chip : uint8_t { PSG, SCC, OPLL };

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
	struct ChipState {
		float clock; // as the chip tells it when it is registered
		Chip kind;
		bool alive = true; // false: unregistered, the id is free
	};

	class ChipObserverBase;
	template<typename Device> class ChipObserver;

	// SoundDeviceObserver
	void update(const MSXMixer& mixer, SoundDevice& device, bool added) noexcept override;
	void subjectDeleted(const MSXMixer& mixer) override;

	/** Observe the chips (and the mixer) while recording, see above. */
	void attachAll();
	void detachAll();
	/** Observe a chip and log its register values as they are now. */
	void addChip(SoundDevice& device);
	/** A chip is removed from the machine: its voices are silenced and its
	  * state is forgotten. */
	void chipRemoved(ChipObserverBase& observer);

	[[nodiscard]] unsigned registerChip(Chip kind, float clock);
	void unregisterChip(unsigned id);

	// The chip register writes, called by the observers of the chips. There
	// are only observers while recording.
	void psgWriteReg(unsigned id, unsigned reg, uint8_t value, EmuTime time) {
		log(uint8_t(id), uint8_t(reg & 15), value, time);
	}
	/** A write to a YM2413 register 0x00..0x3F. */
	void opllWriteReg(unsigned id, unsigned reg, uint8_t value, EmuTime time) {
		log(uint8_t(id), uint8_t(reg & 0x3F), value, time);
	}
	/** Write to an SCC register, in the SCC+ layout (see SCC.hh). */
	void sccWriteReg(unsigned id, unsigned reg, uint8_t value, EmuTime time) {
		log(uint8_t(id), uint8_t(reg), value, time);
	}

	void log(uint8_t id, uint8_t reg, uint8_t value, EmuTime time);
	[[nodiscard]] Result convertAndWrite(EmuTime endTime);

private:
	MSXMotherBoard& motherBoard;
	std::vector<ChipState> chips;
	std::vector<std::unique_ptr<ChipObserverBase>> chipObservers;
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
