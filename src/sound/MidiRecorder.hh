#ifndef MIDIRECORDER_HH
#define MIDIRECORDER_HH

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

	/** Receives the chip register writes as they happen, e.g. for a device
	  * that produces MIDI in real time. */
	class Listener {
	public:
		virtual void psgWrite(unsigned id, unsigned reg, uint8_t value,
		                      float clock, EmuTime time) = 0;
		/** Same layout as sccWriteReg(). */
		virtual void sccWrite(unsigned id, unsigned reg, uint8_t value,
		                      EmuTime time) = 0;
		/** YM2413 register 0x00..0x3F. */
		virtual void opllWrite(unsigned id, unsigned reg, uint8_t value,
		                       EmuTime time) = 0;
		/** The channel volumes (setVolume) changed. */
		virtual void volumesChanged(EmuTime time) = 0;
	protected:
		~Listener() = default;
	};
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
	void setVolume(Chip chip, uint8_t value, EmuTime time) {
		volumes[unsigned(chip)] = value;
		for (auto* l : listeners) l->volumesChanged(time);
	}
	[[nodiscard]] uint8_t getVolume(Chip chip) const { return volumes[unsigned(chip)]; }

	void addListener(Listener* l) { listeners.push_back(l); updateActive(); }
	void removeListener(Listener* l) { std::erase(listeners, l); updateActive(); }

	/** Write arpeggios (fast cycles through a few pitches) as chords. */
	void setArpeggioChords(bool value) { arpeggioChords = value; }
	[[nodiscard]] bool getArpeggioChords() const { return arpeggioChords; }

	/** Detect drums made with a fast falling tone (runs of short descending
	  * notes) and write them as drum hits instead of notes. */
	void setDetectPercussion(bool value) { detectPercussion = value; }
	[[nodiscard]] bool getDetectPercussion() const { return detectPercussion; }

	/** Real-time output (MIDI Tap). RAW: every note at once, as the chips play
	  * it. CLEAN: sent with a delay of LIVE_LATENCY_TICKS, with glitches
	  * removed and arpeggios as chords. */
	enum class LiveMode : uint8_t { RAW, CLEAN };
	void setLiveMode(LiveMode value) { liveMode = value; }
	[[nodiscard]] LiveMode getLiveMode() const { return liveMode; }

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
		double time; // seconds since start of recording
		float clock;
		uint8_t chip;
		uint8_t reg;
		uint8_t value;
	};
	struct ChipState {
		Chip kind = Chip::PSG;
		std::array<uint8_t, 256> regs = {};
		float clock = 1789772.0f;
		bool alive = true; // false: unregistered, the id is free
	};

	class ChipObserver;
	template<typename Chip> class ChipObserverImpl;

	// SoundDeviceObserver
	void update(const MSXMixer& mixer, SoundDevice& device, bool added) noexcept override;
	void subjectDeleted(const MSXMixer& mixer) override;

	/** Observe the chips (and the mixer) while that is needed, see above. */
	void updateActive();
	void attachAll();
	void detachAll();
	/** @param sync: the chip is completely constructed, take over its
	  * register values. */
	void addChip(SoundDevice& device, bool sync);
	/** A chip is removed from the machine: its voices are silenced and its
	  * state is forgotten. */
	void chipRemoved(ChipObserver& observer);

	[[nodiscard]] unsigned registerChip(Chip kind);
	void unregisterChip(unsigned id);

	// The chip register writes, called by the observers of the chips.
	void psgWrite(unsigned id, unsigned reg, uint8_t value,
	              float clock, EmuTime time) {
		auto& s = chips[id];
		s.regs[reg & 15] = value;
		s.clock = clock;
		if (recording) log(id, reg & 15, value, clock, time);
		for (auto* l : listeners) l->psgWrite(id, reg & 15, value, clock, time);
	}
	/** A write to a YM2413 register 0x00..0x3F. */
	void opllWriteReg(unsigned id, unsigned reg, uint8_t value, EmuTime time) {
		auto& s = chips[id];
		reg &= 0x3F;
		s.regs[reg] = value;
		if (recording) log(id, reg, value, s.clock, time);
		for (auto* l : listeners) l->opllWrite(id, reg, value, time);
	}
	/** Write to an SCC register, in the SCC+ layout (see SCC.hh). */
	void sccWriteReg(unsigned id, unsigned reg, uint8_t value, EmuTime time) {
		auto& s = chips[id];
		s.regs[reg & 0xFF] = value;
		if (recording) log(id, reg & 0xFF, value, s.clock, time);
		for (auto* l : listeners) l->sccWrite(id, reg & 0xFF, value, time);
	}

	void log(unsigned id, unsigned reg, uint8_t value, float clock,
	         EmuTime time);
	[[nodiscard]] Result convertAndWrite(double duration);

private:
	MSXMotherBoard& motherBoard;
	std::vector<ChipState> chips;
	std::vector<std::unique_ptr<ChipObserver>> chipObservers;
	std::vector<Listener*> listeners;
	std::array<uint8_t, 3> volumes = midi::DEFAULT_CHANNEL_VOLUME;
	std::vector<LogEntry> entries;
	std::string filename;
	EmuTime startTime = EmuTime::zero();
	bool recording = false;
	bool attached = false; // observing the chips and the mixer
	bool arpeggioChords = true;
	bool detectPercussion = false;
	Detail detail = Detail::FULL;
	LiveMode liveMode = LiveMode::RAW;
	std::unique_ptr<MidiRecordCmd> command;
};

} // namespace openmsx

#endif
