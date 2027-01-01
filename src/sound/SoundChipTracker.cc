// SPDX-License-Identifier: GPL-2.0-or-later
#include "SoundChipTracker.hh"

#include "MidiConvert.hh"

#include "AY8910.hh"
#include "MSXMixer.hh"
#include "MSXMotherBoard.hh"
#include "SCC.hh"
#include "Subject.hh"
#include "YM2413.hh"

#include <algorithm>
#include <cassert>
#include <type_traits>

namespace openmsx {

namespace {

// SCC registers (SCC+ layout, see SCC.hh): 0x00..0xAF, plus the deformation
// register.
constexpr unsigned SCC_NUM_REGS = 0xB0;
constexpr unsigned DEFORM_REG = midi::SccConverter::DEFORM_REG;
// The registers that hold the state of the chips: PSG 0..13 (14 and 15 are
// I/O ports), YM2413 0x00..0x38.
constexpr unsigned PSG_NUM_REGS = 14;
constexpr unsigned OPLL_NUM_REGS = 0x39;
// The YM2413 has a fixed clock (the converter does not need it).
constexpr float OPLL_CLOCK = 3579545.0f;

} // namespace

// ---------------------------------------------------------------------------
// Observers of the chips
// ---------------------------------------------------------------------------

class SoundChipTracker::ChipObserverBase
{
public:
	ChipObserverBase(const ChipObserverBase&) = delete;
	ChipObserverBase& operator=(const ChipObserverBase&) = delete;
	virtual ~ChipObserverBase() = default;

	[[nodiscard]] unsigned getId() const { return id; }

protected:
	ChipObserverBase(SoundChipTracker& tracker_, unsigned id_)
		: tracker(tracker_), id(id_) {}

protected:
	SoundChipTracker& tracker;
	unsigned id; // in SoundChipTracker::chips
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
class SoundChipTracker::ChipObserver final : public ChipObserverBase
                                           , private RegWriteObserver<Device>
{
public:
	ChipObserver(SoundChipTracker& tracker_, unsigned id_, Device& chip)
		: ChipObserverBase(tracker_, id_), subject(chip)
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
			tracker.psgRegWrite(id, reg & 15, value, time);
		} else if constexpr (std::is_same_v<Device, SCC>) {
			tracker.sccRegWrite(id, reg, value, time);
		} else {
			static_assert(std::is_same_v<Device, YM2413>);
			if (reg < 0x40) tracker.opllRegWrite(id, reg, value, time);
		}
	}
	void subjectDeleted(const Device& /*chip*/) override
	{
		// The chip is already (mostly) destructed: don't touch it, only its
		// Subject part (the destructor of 'this' detaches from it).
		tracker.chipRemoved(*this); // deletes 'this'
	}

private:
	// Only the Subject part of the chip: it still exists in subjectDeleted().
	RegWriteSubject<Device>& subject;
};

// ---------------------------------------------------------------------------
// SoundChipTracker
// ---------------------------------------------------------------------------

SoundChipTracker::SoundChipTracker(MSXMotherBoard& motherBoard_)
	: motherBoard(motherBoard_)
{
}

SoundChipTracker::~SoundChipTracker()
{
	stopTracking();
}

void SoundChipTracker::startTracking()
{
	if (tracking) return;
	tracking = true;
	auto& mixer = motherBoard.getMSXMixer();
	mixer.attach(*this);
	for (const auto& info : mixer.getDeviceInfos()) addChip(*info.device);
}

void SoundChipTracker::stopTracking()
{
	if (!tracking) return;
	tracking = false;
	chipObservers.clear(); // detaches from the chips
	chips.clear();
	motherBoard.getMSXMixer().detach(*this);
}

void SoundChipTracker::addChip(SoundDevice& device)
{
	// This is also called for a chip that is being constructed (from
	// registerSound()). AY8910, SCC and YM2413 call registerSound() at the end
	// of their constructor, when the registers and the clock are already set.
	auto add = [&]<typename Device>(Device& chip, Chip kind, float clock) {
		auto id = registerChip(kind, clock);
		chipObservers.push_back(std::make_unique<ChipObserver<Device>>(*this, id, chip));
		reportRegisters(id, chip, motherBoard.getCurrentTime());
	};
	if (auto* psg = dynamic_cast<AY8910*>(&device)) {
		add(*psg, Chip::PSG, psg->getClockFrequency());
	} else if (auto* scc = dynamic_cast<SCC*>(&device)) {
		add(*scc, Chip::SCC, midi::SCC_CLOCK);
	} else if (auto* opll = dynamic_cast<YM2413*>(&device)) {
		add(*opll, Chip::OPLL, OPLL_CLOCK);
	}
}

void SoundChipTracker::reportRegisters(unsigned id, AY8910& psg, EmuTime time)
{
	for (unsigned r = 0; r < PSG_NUM_REGS; ++r) {
		psgRegWrite(id, r, psg.peekRegister(r, time), time);
	}
}

void SoundChipTracker::reportRegisters(unsigned id, SCC& scc, EmuTime time)
{
	// the deformation register first: it decides how the
	// frequencies that follow count
	sccRegWrite(id, DEFORM_REG, scc.debugRead(DEFORM_REG, time), time);
	for (unsigned r = 0; r < SCC_NUM_REGS; ++r) {
		sccRegWrite(id, r, scc.debugRead(r, time), time);
	}
}

void SoundChipTracker::reportRegisters(unsigned id, YM2413& opll, EmuTime time)
{
	auto regs = opll.peekRegs();
	for (unsigned r = 0; r < OPLL_NUM_REGS; ++r) {
		opllRegWrite(id, r, regs[r], time);
	}
}

void SoundChipTracker::update(const MSXMixer& /*mixer*/, SoundDevice& device, bool added) noexcept
{
	// A removed chip is handled in ChipObserver::subjectDeleted().
	if (added) addChip(device);
}

void SoundChipTracker::subjectDeleted(const MSXMixer& /*mixer*/)
{
	// The mixer lives as long as the machine, so this is not expected;
	// don't use it anymore.
	assert(false);
}

void SoundChipTracker::chipRemoved(ChipObserverBase& observer)
{
	unregisterChip(observer.getId());
	std::erase_if(chipObservers, [&](const auto& o) { return o.get() == &observer; });
}

unsigned SoundChipTracker::registerChip(Chip kind, float clock)
{
	// Take the id of a removed chip of the same kind (so the user can keep
	// its voices where they were), so the ids stay small.
	auto it = std::ranges::find_if(chips, [&](const ChipInfo& c) {
		return !c.alive && c.kind == kind;
	});
	ChipInfo info{.clock = clock, .kind = kind};
	if (it == chips.end()) {
		assert(chips.size() <= UINT8_MAX); // users may store the id in 8 bits
		it = chips.insert(chips.end(), info);
	} else {
		*it = info;
	}
	return unsigned(it - chips.begin());
}

void SoundChipTracker::unregisterChip(unsigned id)
{
	// Silence it first: the notes of a chip that is taken away must end.
	auto time = motherBoard.getCurrentTime();
	switch (chips[id].kind) {
	case Chip::PSG:
		for (unsigned r = 8; r <= 10; ++r) psgRegWrite(id, r, 0, time);
		break;
	case Chip::SCC:
		sccRegWrite(id, 0xAF, 0, time);
		break;
	case Chip::OPLL:
		opllRegWrite(id, 0x0E, 0, time);
		for (unsigned r = 0x20; r <= 0x28; ++r) opllRegWrite(id, r, 0, time);
		break;
	}
	chips[id].alive = false;
}

} // namespace openmsx
