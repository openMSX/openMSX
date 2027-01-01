// SPDX-License-Identifier: GPL-2.0-or-later
#include "MidiTap.hh"

#include "DummyMidiOutDevice.hh"
#include "MSXMotherBoard.hh"

#include "one_of.hh"
#include "outer.hh"
#include "serialize.hh"

#include <algorithm>
#include <array>

namespace openmsx {

using namespace midi;

// -- the chips --

struct MidiTap::PsgState final : ChipState {
	PsgState(unsigned id_, float clock)
		: ChipState(id_, Chip::PSG, 3), converter(clock, true)
		, noise("noise", Track::Group::PSG_SCC, false) {
		static constexpr std::array<const char*, 3> name = {"A", "B", "C"};
		for (unsigned v = 0; v < 3; ++v) {
			tracks.emplace_back(name[v], Track::Group::PSG_SCC, true);
			tracks.back().setup(PROGRAM_SQUARE_LEAD, PSG_PAN[v],
			                    DEFAULT_CHANNEL_VOLUME[unsigned(Chip::PSG)]);
		}
		drums = &noise;
	}
	std::array<Track*, 3> ptrs() { return {&tracks[0], &tracks[1], &tracks[2]}; }
	void write(unsigned reg, uint8_t value, uint32_t tick) override {
		converter.write(reg, value, tick);
	}
	void step(uint32_t tick) override { converter.step(tick, ptrs(), noise); }
	void finish(uint32_t tick) override { converter.finish(tick, ptrs(), noise); }

	PsgConverter converter;
	Track noise;
};

struct MidiTap::SccState final : ChipState {
	SccState(unsigned id_, float clock)
		: ChipState(id_, Chip::SCC, 5), converter(clock, true) {
		for (unsigned c = 0; c < 5; ++c) {
			tracks.emplace_back("SCC", Track::Group::PSG_SCC, true);
			tracks.back().setup(PROGRAM_SQUARE_LEAD, PAN_CENTER,
			                    DEFAULT_CHANNEL_VOLUME[unsigned(Chip::SCC)]);
		}
	}
	std::array<Track*, 5> ptrs() {
		return {&tracks[0], &tracks[1], &tracks[2], &tracks[3], &tracks[4]};
	}
	void write(unsigned reg, uint8_t value, uint32_t /*tick*/) override {
		converter.write(reg, value);
	}
	void step(uint32_t tick) override { converter.step(tick, ptrs()); }
	void finish(uint32_t tick) override { converter.finish(tick, ptrs()); }

	SccConverter converter;
};

struct MidiTap::OpllState final : ChipState {
	explicit OpllState(unsigned id_)
		: ChipState(id_, Chip::OPLL, 9), converter(true)
		, noise("rhythm", Track::Group::MSX_MUSIC, false) {
		for (unsigned c = 0; c < 9; ++c) {
			tracks.emplace_back("FM", Track::Group::MSX_MUSIC, true);
			tracks.back().setup(PROGRAM_SQUARE_LEAD, PAN_CENTER,
			                    DEFAULT_CHANNEL_VOLUME[unsigned(Chip::OPLL)]);
		}
		drums = &noise;
	}
	std::array<Track*, 9> ptrs() {
		std::array<Track*, 9> r;
		for (unsigned c = 0; c < 9; ++c) r[c] = &tracks[c];
		return r;
	}
	void write(unsigned reg, uint8_t value, uint32_t /*tick*/) override {
		converter.write(reg, value);
	}
	void step(uint32_t tick) override { converter.step(tick, ptrs(), noise); }
	void finish(uint32_t tick) override { converter.finish(tick, ptrs(), noise); }

	OpllConverter converter;
	Track noise;
};

// -- the connector --

MidiTap::TapConnector::TapConnector(PluggingController& pluggingController_, MidiTap& tap_)
	: MidiOutConnector(pluggingController_, "live-midi-out")
	, tap(tap_)
{
}

void MidiTap::TapConnector::plug(Pluggable& device, EmuTime time)
{
	MidiOutConnector::plug(device, time);
	// A machine that is not active starts the output in activate().
	if (tap.motherBoard.isActive()) tap.start(time);
}

void MidiTap::TapConnector::unplug(EmuTime time)
{
	tap.stop(time); // the notes off still go to the device
	MidiOutConnector::unplug(time);
}

// -- the tap --

void MidiTap::SyncStep::executeUntil(EmuTime time)
{
	auto& tap = OUTER(MidiTap, syncStep);
	tap.step(time);
}

MidiTap::MidiTap(MSXMotherBoard& motherBoard_)
	: SoundChipTracker(motherBoard_)
	, syncStep(motherBoard_.getScheduler())
	, modeSetting(motherBoard_.getCommandController(), "live_midi_out_mode",
		"Live MIDI output (connector live-midi-out): 'raw' sends every "
		"note at once; 'clean' sends it 0.3 s late, without glitches and with "
		"arpeggios as chords",
		Mode::RAW,
		EnumSetting<Mode>::Map{{"raw", Mode::RAW}, {"clean", Mode::CLEAN}})
	, connector(motherBoard_.getPluggingController(), *this)
{
}

// A machine is deactivated before it is deleted, so there is nothing to stop.
MidiTap::~MidiTap() = default;

void MidiTap::activate(bool active)
{
	auto time = motherBoard.getCurrentTime();
	if (!active) {
		stop(time);
	} else if (!dynamic_cast<DummyMidiOutDevice*>(&connector.getPlugged())) {
		// Loading a state sets what is plugged in without calling plug(), so
		// this also starts the output of a loaded machine.
		start(time);
	}
}

void MidiTap::start(EmuTime time)
{
	if (isTracking()) return;
	chips.clear();
	nextVoice = 0;
	cleanActive = false;
	tickClock.reset(time);
	nextTick = 0;
	startTracking(); // this reports the register values of the chips
	syncStep.setSyncPoint(time);
}

void MidiTap::stop(EmuTime time)
{
	if (!isTracking()) return;
	allNotesOff(time);
	syncStep.removeSyncPoints();
	stopTracking();
	chips.clear();
}

void MidiTap::powerDown(EmuTime time)
{
	// The chips keep their register values, but they make no sound.
	if (isTracking()) allNotesOff(time);
}

int MidiTap::allocateChannel()
{
	return melodicChannel(nextVoice++);
}

MidiTap::ChipState* MidiTap::find(unsigned id)
{
	auto it = std::ranges::find(chips, id, [](const auto& c) { return c->id; });
	return (it != chips.end()) ? it->get() : nullptr;
}

MidiTap::ChipState& MidiTap::create(unsigned id)
{
	const auto& info = getChips()[id];
	switch (info.kind) {
	case Chip::PSG:  chips.push_back(std::make_unique<PsgState>(id, info.clock)); break;
	case Chip::SCC:  chips.push_back(std::make_unique<SccState>(id, info.clock)); break;
	case Chip::OPLL: chips.push_back(std::make_unique<OpllState>(id)); break;
	}
	return *chips.back();
}

void MidiTap::write(unsigned id, unsigned reg, uint8_t value, EmuTime time)
{
	// A chip that is removed gives its id to the next one of the same kind:
	// its voices continue on the same MIDI channels.
	auto* chip = find(id);
	if (!chip) chip = &create(id);
	chip->write(reg, value, tickOf(time));
}

uint32_t MidiTap::tickOf(EmuTime time) const
{
	// Round up: a register write is seen by the grid points at or after it.
	return uint32_t(tickClock.getTicksTillUp(time));
}

void MidiTap::step(EmuTime time)
{
	uint32_t tick = nextTick;
	for (auto& chip : chips) chip->step(tick);
	flush(time);
	nextTick += GRID_TICKS;
	syncStep.setSyncPoint(tickClock + nextTick);
}

void MidiTap::sendEvent(const midi::Event& e, int channel, EmuTime time)
{
	if (channel < 0) return;
	connector.recvByte(uint8_t((e.data[0] & 0xF0) | channel), time);
	for (unsigned i = 1; i < e.size; ++i) {
		connector.recvByte(e.data[i], time);
	}
}

// Keep, of the events of a track without a channel yet, what decides how its
// first note sounds: the last program, the last value of every controller and
// the last pitch bend. The pitch bend range (RPN 0) is sent again as a whole.
static void holdEvent(std::vector<midi::Event>& held, const midi::Event& e)
{
	uint8_t type = e.data[0] & 0xF0;
	if (type == one_of(0x80, 0x90)) return; // notes off (a note on assigns the channel)
	if (type == 0xB0 && e.data[1] == one_of(101, 100, 6, 38)) {
		bool hasRpn = std::ranges::any_of(held, [](const midi::Event& h) {
			return (h.data[0] & 0xF0) == 0xB0 && h.data[1] == 101;
		});
		if (!hasRpn) {
			for (uint8_t cc : {uint8_t(101), uint8_t(100)}) held.push_back({e.tick, {0xB0, cc, 0}, 3});
			held.push_back({e.tick, {0xB0, 6, uint8_t(BEND_RANGE)}, 3});
			held.push_back({e.tick, {0xB0, 38, 0}, 3});
			for (uint8_t cc : {uint8_t(101), uint8_t(100)}) held.push_back({e.tick, {0xB0, cc, 127}, 3});
		}
		return;
	}
	auto same = [&](const midi::Event& h) {
		return (h.data[0] & 0xF0) == type && (type != 0xB0 || h.data[1] == e.data[1]);
	};
	if (auto it = std::ranges::find_if(held, same); it != held.end()) {
		*it = e;
	} else {
		held.push_back(e);
	}
}

void MidiTap::deliver(ChipState& chip, size_t i, const midi::Event& e, EmuTime time)
{
	if (chip.pending()) {
		chip.held.resize(chip.tracks.size());
		bool noteOn = (e.data[0] & 0xF0) == 0x90 && e.data[2] != 0;
		if (!noteOn) {
			holdEvent(chip.held[i], e);
			return;
		}
		// first note of this chip: all its voices get their channels now
		for (auto& c : chip.channels) c = allocateChannel();
		for (size_t t = 0; t < chip.held.size(); ++t) {
			for (const auto& h : chip.held[t]) sendEvent(h, chip.channels[t], time);
		}
		chip.held.clear();
	}
	sendEvent(e, chip.channels[i], time);
}

void MidiTap::flushClean(EmuTime time, uint32_t now, bool all)
{
	for (auto& chip : chips) {
		size_t n = chip->tracks.size() + (chip->drums ? 1 : 0);
		while (chip->lanes.size() < n) {
			// the drum lane is the last one
			chip->lanes.emplace_back(chip->lanes.size() < chip->tracks.size());
		}
		for (size_t i = 0; i < n; ++i) {
			bool isDrums = chip->drums && i >= chip->tracks.size();
			auto& track = isDrums ? *chip->drums : chip->tracks[i];
			auto& lane = chip->lanes[i];
			for (const auto& e : track.events) lane.cleaner.push(e);
			track.events.clear();
			if (all) lane.cleaner.drain(lane.ready);
			else lane.cleaner.process(now, lane.ready);
			while (!lane.ready.empty() &&
			       (all || lane.ready.front().tick + LIVE_LATENCY_TICKS <= now)) {
				if (isDrums) {
					sendEvent(lane.ready.front(), int(DRUM_CHANNEL), time);
				} else {
					deliver(*chip, i, lane.ready.front(), time);
				}
				lane.ready.pop_front();
			}
		}
	}
}

void MidiTap::flush(EmuTime time)
{
	if (modeSetting.getEnum() == Mode::CLEAN) {
		flushClean(time, tickOf(time), false);
		cleanActive = true;
		return;
	}
	if (cleanActive) {
		// back to raw: whatever waits goes out now
		flushClean(time, tickOf(time), true);
		cleanActive = false;
	}
	for (auto& chip : chips) {
		for (size_t i = 0; i < chip->tracks.size(); ++i) {
			auto& track = chip->tracks[i];
			for (const auto& e : track.events) deliver(*chip, i, e, time);
			track.events.clear();
		}
		if (chip->drums) {
			for (const auto& e : chip->drums->events) sendEvent(e, int(DRUM_CHANNEL), time);
			chip->drums->events.clear();
		}
	}
}

void MidiTap::allNotesOff(EmuTime time)
{
	uint32_t tick = tickOf(time);
	for (auto& chip : chips) chip->finish(tick);
	flush(time);
	if (cleanActive) flushClean(time, tick, true);
	// and for what the converters do not know about (notes cut short, a
	// device plugged in while playing, ...)
	silenceSynthesizer(time);
}

void MidiTap::silenceSynthesizer(EmuTime time)
{
	// all sound off, reset all controllers (also the pitch bend) and all
	// notes off
	for (uint8_t channel = 0; channel < 16; ++channel) {
		for (uint8_t controller : {uint8_t(120), uint8_t(121), uint8_t(123)}) {
			connector.recvByte(uint8_t(0xB0 | channel), time);
			connector.recvByte(controller, time);
			connector.recvByte(0, time);
		}
	}
}

template<typename Archive>
void MidiTap::serialize(Archive& ar, unsigned /*version*/)
{
	// Only what is plugged in is saved. The output starts again when the
	// machine is activated, as after plugging in.
	ar.serialize("connector", static_cast<MidiOutConnector&>(connector));
}
INSTANTIATE_SERIALIZE_METHODS(MidiTap);

} // namespace openmsx
