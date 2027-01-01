// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef MIDITAP_HH
#define MIDITAP_HH

#include "Clock.hh"
#include "EnumSetting.hh"
#include "MidiConvert.hh"
#include "MidiOutConnector.hh"
#include "Schedulable.hh"
#include "SoundChipTracker.hh"

#include <deque>
#include <memory>
#include <vector>

namespace openmsx {

class MSXMotherBoard;

/** Sends the music of the sound chips of the machine to a MIDI out connector
  * ("live-midi-out"), in real time. The conversion is the same as the one of
  * the MIDI export (see MidiRecorder), but without the processing that needs
  * to look ahead.
  *
  * The chips are only observed while something is plugged into the
  * connector (see SoundChipTracker). Otherwise there is no overhead.
  *
  * Supports PSG, SCC and MSX-Music. The melodic voices get the MIDI channels
  * in the order the chips are first used (channel 10 is for the drums); the
  * voices that do not fit in the 15 channels are not sent.
  *
  * In the 'clean' mode (setting live_midi_out_mode) the output is delayed by
  * LIVE_LATENCY_TICKS, which lets it drop glitches and send arpeggios as
  * chords, as the export does.
  */
class MidiTap final : private SoundChipTracker
{
public:
	enum class Mode : uint8_t { RAW, CLEAN };

	explicit MidiTap(MSXMotherBoard& motherBoard);
	~MidiTap();

	/** The machine becomes the active one, or stops being it. The output only
	  * runs for the active machine. */
	void activate(bool active);
	/** The machine is switched off: end the notes that sound. */
	void powerDown(EmuTime time);

	template<typename Archive>
	void serialize(Archive& ar, unsigned version);

private:
	/** The MIDI out connector: plugging something in starts the output,
	  * unplugging stops it. */
	class TapConnector final : public MidiOutConnector {
	public:
		TapConnector(PluggingController& pluggingController, MidiTap& tap);
		void plug(Pluggable& device, EmuTime time) override;
		void unplug(EmuTime time) override;
	private:
		MidiTap& tap;
	};

	/** The converter and the MIDI tracks (used as event buffers) of one chip. */
	struct ChipState {
		ChipState(unsigned id_, Chip kind_, size_t numTracks)
			: id(id_), kind(kind_), channels(numTracks, PENDING) {}
		virtual ~ChipState() = default;
		virtual void write(unsigned reg, uint8_t value, uint32_t tick) = 0;
		virtual void step(uint32_t tick) = 0;
		virtual void finish(uint32_t tick) = 0;

		/** The chip has no MIDI channels yet: none of its voices played. */
		[[nodiscard]] bool pending() const {
			return !channels.empty() && channels[0] == PENDING;
		}

		unsigned id;
		Chip kind;
		std::vector<midi::Track> tracks;
		std::vector<int> channels; // MIDI channel of every track, -1: none, PENDING: not yet
		/** While pending: the last program, controllers and pitch bend of every
		  * track, sent before its first note. */
		std::vector<std::vector<midi::Event>> held;
		midi::Track* drums = nullptr; // not in 'tracks'

		/** Clean mode: the events of a track (the drums last) wait here to be
		  * cleaned, and then for their time to be sent. */
		struct Lane {
			explicit Lane(bool melodic) : cleaner(melodic, true) {}
			midi::LiveCleaner cleaner;
			std::deque<midi::Event> ready;
		};
		std::vector<Lane> lanes;
	};
	struct PsgState;
	struct SccState;
	struct OpllState;
	// SoundChipTracker
	void psgRegWrite(unsigned id, unsigned reg, uint8_t value, EmuTime time) override {
		write(id, reg, value, time);
	}
	void sccRegWrite(unsigned id, unsigned reg, uint8_t value, EmuTime time) override {
		write(id, reg, value, time);
	}
	void opllRegWrite(unsigned id, unsigned reg, uint8_t value, EmuTime time) override {
		write(id, reg, value, time);
	}
	/** Pass a register write on to the converter of the chip. */
	void write(unsigned id, unsigned reg, uint8_t value, EmuTime time);

	/** Start or stop the output. It runs while something is plugged in and the
	  * machine is the active one. */
	void start(EmuTime time);
	void stop(EmuTime time);

	[[nodiscard]] ChipState* find(unsigned id);
	ChipState& create(unsigned id);
	/** The next free MIDI channel for a melodic voice, or -1 when all are
	  * used. */
	[[nodiscard]] int allocateChannel();
	/** A chip gets its channels when one of its voices plays the first note,
	  * not at its first register write: a chip that is only initialized (at
	  * reset, or by a game that does not use it) takes no channels. */
	static constexpr int PENDING = -2;

	void step(EmuTime time);
	void flush(EmuTime time);
	/** An event of melodic track 'i' of 'chip'. */
	void deliver(ChipState& chip, size_t i, const midi::Event& e, EmuTime time);
	void sendEvent(const midi::Event& e, int channel, EmuTime time);
	/** Clean mode. 'all': send everything that is waiting. */
	void flushClean(EmuTime time, uint32_t now, bool all);
	[[nodiscard]] uint32_t tickOf(EmuTime time) const;
	/** End the notes that sound, also the ones the converters do not know. */
	void allNotesOff(EmuTime time);
	void silenceSynthesizer(EmuTime time);

private:
	struct SyncStep final : Schedulable {
		friend class MidiTap;
		explicit SyncStep(Scheduler& s) : Schedulable(s) {}
		void executeUntil(EmuTime time) override;
	} syncStep;

	EnumSetting<Mode> modeSetting;
	TapConnector connector;
	std::vector<std::unique_ptr<ChipState>> chips;
	size_t nextVoice = 0; // melodic voices that have a channel (or had none left)
	bool cleanActive = false;
	Clock<midi::TICKS_PER_SECOND> tickClock{EmuTime::zero()}; // from the start of the output
	uint32_t nextTick = 0; // of the next grid point
};

} // namespace openmsx

#endif
