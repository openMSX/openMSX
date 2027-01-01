// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef MIDICONVERT_HH
#define MIDICONVERT_HH

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <span>
#include <string>
#include <vector>

namespace openmsx::midi {

// This is the part of the MIDI export that does not depend on the emulator:
// the event lists, the converters that turn the registers of a PSG, an SCC or
// a YM2413 into notes, the post-processing of a track and the writing of a
// Standard MIDI File. The emulator side is in MidiRecorder.
//
// All times are in MIDI ticks: 1000 ticks per second (500 ticks per quarter
// note at 120 bpm). The converters look at the registers on a fixed grid of
// 5 ms: the caller writes the registers of the chip that were changed since
// the previous grid point, and then calls step().
//
// What is in namespace 'detail' is not part of the interface. It is in this
// header because the converters need it as a member, or because it has unit
// tests.

inline constexpr unsigned TICKS_PER_SECOND = 1000;
inline constexpr uint32_t GRID_TICKS = 5; // 200 Hz

// The clock of the SCC (and of the YM2413).
inline constexpr float SCC_CLOCK = 3579545.0f;

// General MIDI "Square Lead".
inline constexpr uint8_t PROGRAM_SQUARE_LEAD = 80;
// Notes shorter than this are glitches (the game updates the chip at most
// every frame, 20 ms; a pitch read between the writes of the low and the high
// byte of a period shows up as a 5 ms note) and are always dropped.
inline constexpr uint32_t GLITCH_NOTE_TICKS = 10;
// Simple detail: notes shorter than this are dropped.
inline constexpr uint32_t SIMPLE_MIN_NOTE_TICKS = 60;
// Number of MIDI channels available for melodic voices (16 minus drums).
inline constexpr size_t MELODIC_CHANNELS = 15;
inline constexpr uint8_t DRUM_CHANNEL = 9;
/** The MIDI channel of the melodic voice with the given index (the channel of
  * the drums is skipped), or -1 when there are no channels left. */
[[nodiscard]] constexpr int melodicChannel(size_t index)
{
	if (index >= MELODIC_CHANNELS) return -1;
	return int(index >= DRUM_CHANNEL ? index + 1 : index);
}
// Pan position (CC#10) of the three PSG voices and of all other voices.
inline constexpr std::array<uint8_t, 3> PSG_PAN = {40, 64, 88};
inline constexpr uint8_t PAN_CENTER = 64;
/** Default channel volume (CC#7) for the PSG, SCC and MSX-Music. The levels
  * of the PSG and the SCC are on the same scale (see detail::sccLevel()), so
  * they get the same channel volume. */
inline constexpr std::array<uint8_t, 3> DEFAULT_CHANNEL_VOLUME = {85, 85, 100};
// Pitch bend range that Track::setup() sets on every channel (RPN 0), in
// semitones.
inline constexpr double BEND_RANGE = 2.0;
// Real-time 'clean' mode: every event is sent this long after it happened, so
// that arpeggios and glitches can be recognized first.
inline constexpr uint32_t LIVE_LATENCY_TICKS = 300;

// ---------------------------------------------------------------------------
// MIDI event list
// ---------------------------------------------------------------------------

struct Event {
	uint32_t tick;
	std::array<uint8_t, 3> data;
	uint8_t size;
};

// A MIDI track. The channel of channel messages is filled in when the file is
// written (the events are generated with channel 0).
struct Track {
	enum class Group : uint8_t { PSG_SCC, MSX_MUSIC };

	Track(std::string name_, Group group_, bool melodic_)
		: name(std::move(name_)), group(group_), melodic(melodic_) {}

	/** Add an event with two data bytes. */
	void add(uint32_t tick, uint8_t status, uint8_t d1, uint8_t d2) {
		events.push_back({tick, {status, d1, d2}, 3});
	}
	/** Add an event with one data byte. */
	void add1(uint32_t tick, uint8_t status, uint8_t d1) {
		events.push_back({tick, {status, d1, 0}, 2});
	}
	/** Add the events that set the program, the volume, the panning and the
	  * pitch bend range. */
	void setup(uint8_t program, uint8_t pan, uint8_t volume = 100);

	std::string name;
	Group group;
	bool melodic;
	int channel = -1;
	size_t used = 0; // number of notes/drum hits
	std::vector<Event> events;
};

namespace detail {

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

// MIDI timing: 500 ticks per quarter note at 120 bpm -> exactly 1000 ticks/s.
inline constexpr unsigned MIDI_DIVISION = 500;
// Drum hits last at most this long (in grid steps).
inline constexpr int DRUM_MAX_STEPS = 12; // 60 ms
// GM percussion notes.
inline constexpr uint8_t DRUM_SNARE = 38;
inline constexpr uint8_t DRUM_BASS = 36;
// Pitch-drop percussion: starts higher than this MIDI note: snare, else bass drum.
inline constexpr int SWEEP_SNARE_MIN_PITCH = 55;
// GM percussion notes for the 5 OPLL rhythm instruments, in the order of
// the bits of register 0x0E (bit 0 first): hi-hat, top cymbal, tom-tom,
// snare drum, bass drum.
inline constexpr std::array<uint8_t, 5> OPLL_DRUMS = {42, 49, 47, 38, 36};

/** Level 0..15, on the 3 dB per step scale of the PSG, of an SCC channel
  * with volume 'vol' (0..15) and a wave with peak 'peak' (0..128). */
[[nodiscard]] unsigned sccLevel(unsigned vol, unsigned peak);
/** Chip volume 0..15 (15 = loudest) to MIDI expression (CC#11). */
[[nodiscard]] uint8_t exprForLevel(unsigned level);
/** Chip volume 0..15 to MIDI note-on velocity. */
[[nodiscard]] uint8_t velocityForLevel(unsigned level);
/** Frequency in Hz to a fractional MIDI note number (A4 = 69). */
[[nodiscard]] double fineNoteForFrequency(double freq);

/** Level (0..15) of the PSG envelope generator after 'step' steps. */
[[nodiscard]] unsigned psgEnvelopeLevel(unsigned shape, uint64_t step);
/** GM percussion note for a PSG noise period. */
[[nodiscard]] uint8_t psgDrumForNoise(unsigned noisePeriod);

/** A General Midi program that resembles an SCC 32-sample wave form. */
struct WaveInfo {
	uint8_t program;
	unsigned peak; // 0..128
};
[[nodiscard]] WaveInfo sccClassifyWave(std::span<const uint8_t, 32> raw);

/** Pitch offset in semitones between the F-number frequency and the pitch that
  * is heard for an OPLL channel. The spectrum of two operators consists of
  * the multiples of the greatest common divisor of their MULT values, so e.g.
  * the synthesizer bass (carrier MULT 1/2) sounds an octave lower.
  * @param inst the instrument number (0 = user patch)
  * @param regs the OPLL registers 0x00..0x3F (the user patch is read from them) */
[[nodiscard]] double opllPitchOffset(unsigned inst, std::span<const uint8_t, 64> regs);

/** Append a MIDI variable-length quantity. */
void putVlq(std::string& s, uint32_t v);

// ---------------------------------------------------------------------------
// Voices
// ---------------------------------------------------------------------------

/** State machine that turns a (pitch, volume) stream, sampled on the grid,
  * into notes, pitch bends and volume changes. */
struct ToneVoice {
	int note = -1;
	int pendNote = -1;
	int pendCount = 0;
	int lastExpr = -1;
	int lastWheel = -1;
	int program = -1;
	int lastLevel = -1; // level at the previous step while sounding
	int age = 0;        // grid steps since the current note started
	bool lastChangeWasDrop = false;

	/** @param detailed  false: no re-attacks, no pitch bend
	  * @param active    is the voice sounding at this moment
	  * @param fine      pitch as fractional MIDI note number
	  * @param level     volume 0..15
	  * @param forceNew  start a new note even if the pitch is the same
	  * @param prog      MIDI program, or -1 to leave unchanged */
	void update(Track& t, uint32_t tick, bool detailed, bool active, double fine,
	            unsigned level, bool forceNew, int prog);
	/** Release the sounding note, if any. */
	void finish(Track& t, uint32_t tick) const;
};

/** A drum track: notes on the percussion channel. */
struct DrumVoice {
	int drum = -1;
	int age = 0;

	void hit(Track& t, uint32_t tick, int note, unsigned level);
	void release(Track& t, uint32_t tick);
	/** Call once per grid step. */
	void tick(Track& t, uint32_t tick);
};

/** The chord that the arpeggio at the end of the previous piece of a track was
  * written as (pieces of a long arpeggio, see LiveCleaner). */
struct ArpContinuation {
	std::vector<uint8_t> pitches;
	uint32_t tick; // end of the chord
};
/** Like collapseArpeggios(), for a piece of a track that continues an arpeggio. */
void collapseArpeggios(Track& t, const ArpContinuation* cont);

} // namespace detail

// ---------------------------------------------------------------------------
// Converters
// ---------------------------------------------------------------------------

/** Converts the register state of one PSG, sampled on the grid, into notes on
  * three tone tracks and one noise (drum) track. Used for the export (the
  * whole recording is replayed) and for the real-time output (one step per
  * grid period). */
class PsgConverter
{
public:
	/** @param clock     the clock of the chip in Hz
	  * @param detailed  false: fewer notes, and no pitch bend */
	PsgConverter(float clock, bool detailed);

	/** Register write at the given time. The time is only needed for
	  * register 13, the start of the envelope. It can be negative (a state
	  * that was restored: the envelope started before the first tick). */
	void write(unsigned reg, uint8_t value, int64_t tick);
	/** Evaluate the state at this time, appending events at the same time. */
	void step(uint32_t tick, std::span<Track* const, 3> tones, Track& drums);
	/** Release all sounding notes. */
	void finish(uint32_t tick, std::span<Track* const, 3> tones, Track& drums);

	/** The register state, e.g. for a savestate: restore it by writing the
	  * registers again (the envelope start with the given time). */
	[[nodiscard]] std::span<const uint8_t, 16> registers() const { return regs; }
	[[nodiscard]] int64_t envelopeStart() const { return envStart; }

private:
	std::array<uint8_t, 16> regs = {};
	int64_t envStart = 0;
	float clock;
	std::array<detail::ToneVoice, 3> tone;
	std::array<detail::DrumVoice, 3> noise;
	std::array<bool, 3> noiseWasOn = {};
	std::array<int, 3> pendDrum = {-1, -1, -1};
	std::array<int, 3> pendCount = {};
	bool detailed;
};

/** Like PsgConverter, for the five channels of an SCC. The registers are in
  * the SCC+ layout, as the SCC reports them to its observers (see SCC.hh). */
class SccConverter
{
public:
	static constexpr unsigned DEFORM_REG = 0xC0; // the deformation register

	SccConverter(float clock, bool detailed);

	void write(unsigned reg, uint8_t value);
	void step(uint32_t tick, std::span<Track* const, 5> tones);
	void finish(uint32_t tick, std::span<Track* const, 5> tones);

	[[nodiscard]] std::span<const uint8_t, 256> registers() const { return regs; }

private:
	std::array<uint8_t, 256> regs = {};
	float clock;
	std::array<bool, 5> dirty;
	std::array<unsigned, 5> effPeriod = {}; // period after the deformation register
	std::array<detail::WaveInfo, 5> wave = {};
	std::array<detail::ToneVoice, 5> tone;
	bool detailed;
};

/** Like PsgConverter, for the nine channels and the rhythm section of an
  * YM2413. */
class OpllConverter
{
public:
	explicit OpllConverter(bool detailed);

	/** @param reg  0..0x3F */
	void write(unsigned reg, uint8_t value);
	void step(uint32_t tick, std::span<Track* const, 9> tones, Track& drumTrack);
	void finish(uint32_t tick, std::span<Track* const, 9> tones, Track& drumTrack);

	[[nodiscard]] std::span<const uint8_t, 64> registers() const { return regs; }

private:
	std::array<uint8_t, 64> regs = {};
	std::array<unsigned, 9> keyEdges = {};
	std::array<unsigned, 9> lastKeyEdges = {};
	std::array<unsigned, 5> drumEdges = {};
	std::array<unsigned, 5> lastDrumEdges = {};
	std::array<detail::ToneVoice, 9> tone;
	std::array<detail::DrumVoice, 5> drums;
	bool first = true;
	bool detailed;
};

// ---------------------------------------------------------------------------
// Post-processing of a track
// ---------------------------------------------------------------------------

/** Replace arpeggios (runs of very short notes that cycle through a few
  * pitches) in a melodic track by chords. */
void collapseArpeggios(Track& t);

/** Move the fast descending runs of short notes of a voice to the drum track
  * as drum hits. Returns the number of hits. */
size_t sweepsToDrums(Track& voice, Track& drums);

/** Remove the notes that are shorter than 'minTicks'. */
void dropShortNotes(Track& t, uint32_t minTicks);

/** Post-processing of the events of one voice that arrive in real time:
  * drops glitch notes and (optionally) turns arpeggios into chords, like the
  * export does, by holding the events back until it is known that no later
  * event changes them. The events must be pushed in tick order. */
class LiveCleaner
{
public:
	/** @param melodic    false: the events are passed on unchanged
	  * @param arpeggio   write arpeggios as chords */
	LiveCleaner(bool melodic_, bool arpeggio_)
		: melodic(melodic_), arpeggio(arpeggio_) {}

	void setArpeggio(bool value) { arpeggio = value; }
	void push(const Event& e) { buf.push_back(e); }
	/** Move the events that are final at time 'now' (ticks) to 'out'. */
	void process(uint32_t now, std::deque<Event>& out);
	/** Move everything to 'out' (the voice is finished or the mode changes). */
	void drain(std::deque<Event>& out);

private:
	/** Split position (event index) before which all events are final, or 0.
	  * @param requireSafe  the cut must not split an arpeggio */
	[[nodiscard]] size_t findSplit(uint32_t now, bool requireSafe) const;
	void finalize(size_t split, bool chopped, std::deque<Event>& out);

	std::vector<Event> buf;
	// Notes that ended exactly at the end of a piece cut in the middle of an
	// arpeggio: a note that starts again right after is a continuation.
	std::vector<uint8_t> chopPitches;
	uint32_t chopTick = 0;
	bool melodic;
	bool arpeggio;
};

// ---------------------------------------------------------------------------
// Standard MIDI File
// ---------------------------------------------------------------------------

/** The bytes of a format 1 Standard MIDI File: a tempo track followed by the
  * given tracks. */
[[nodiscard]] std::string buildMidiFile(std::span<const Track* const> tracks,
                                        uint32_t endTick);

} // namespace openmsx::midi

#endif
