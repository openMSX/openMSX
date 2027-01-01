// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef SOUNDCHIPTRACKER_HH
#define SOUNDCHIPTRACKER_HH

#include "EmuTime.hh"
#include "MSXMixer.hh"

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace openmsx {

class AY8910;
class MSXMotherBoard;
class SCC;
class YM2413;

/** Follows the register writes of the PSG (AY-3-8910/YM2149), SCC/SCC+ and
  * MSX-Music (YM2413) chips of a machine. Base class of the users of these
  * writes: MidiRecorder and MidiTap.
  *
  * The chips do not know about this class: it observes them (see AY8910, SCC
  * and YM2413) and for chips that are added later it observes the MSXMixer.
  * It only does this between startTracking() and stopTracking(). Otherwise
  * the chips have no observers and there is no overhead.
  *
  * Every chip gets a small id. A chip that is removed gives its id to the
  * next chip of the same kind that is added.
  */
class SoundChipTracker : private SoundDeviceObserver
{
public:
	enum class Chip : uint8_t { PSG, SCC, OPLL };

	struct ChipInfo {
		float clock; // as the chip tells it when it is added
		Chip kind;
		bool alive = true; // false: removed, the id is free
	};

	SoundChipTracker(const SoundChipTracker&) = delete;
	SoundChipTracker& operator=(const SoundChipTracker&) = delete;

protected:
	explicit SoundChipTracker(MSXMotherBoard& motherBoard);
	~SoundChipTracker();

	/** Observe the chips of the machine (also the ones that are added
	  * later). The register values that the chips have now are reported
	  * first, as writes at the current time. */
	void startTracking();
	/** Stop observing. This forgets the chips and their ids. */
	void stopTracking();
	[[nodiscard]] bool isTracking() const { return tracking; }

	/** The chips, indexed by id. */
	[[nodiscard]] std::span<const ChipInfo> getChips() const { return chips; }

	/** A register write of chip 'id', one function per kind of chip. PSG:
	  * register 0..15. SCC: the SCC+ layout (see SCC.hh). OPLL: register
	  * 0x00..0x3F. When a chip is removed, writes that silence it come
	  * first. */
	virtual void psgRegWrite (unsigned id, unsigned reg, uint8_t value, EmuTime time) = 0;
	virtual void sccRegWrite (unsigned id, unsigned reg, uint8_t value, EmuTime time) = 0;
	virtual void opllRegWrite(unsigned id, unsigned reg, uint8_t value, EmuTime time) = 0;

protected:
	MSXMotherBoard& motherBoard;

private:
	class ChipObserverBase;
	template<typename Device> class ChipObserver;

	// SoundDeviceObserver
	void update(const MSXMixer& mixer, SoundDevice& device, bool added) noexcept override;
	void subjectDeleted(const MSXMixer& mixer) override;

	/** Observe a chip and report its register values as they are now. */
	void addChip(SoundDevice& device);
	/** A chip is removed from the machine: its voices are silenced and its
	  * id is freed. */
	void chipRemoved(ChipObserverBase& observer);

	[[nodiscard]] unsigned registerChip(Chip kind, float clock);
	void unregisterChip(unsigned id);

	void reportRegisters(unsigned id, AY8910& psg, EmuTime time);
	void reportRegisters(unsigned id, SCC& scc, EmuTime time);
	void reportRegisters(unsigned id, YM2413& opll, EmuTime time);

private:
	std::vector<ChipInfo> chips;
	std::vector<std::unique_ptr<ChipObserverBase>> chipObservers;
	bool tracking = false;
};

} // namespace openmsx

#endif
