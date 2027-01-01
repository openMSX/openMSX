// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef Y8960CARTRIDGE_HH
#define Y8960CARTRIDGE_HH

#include "RomBlocks.hh"

#include "AY8910.hh"
#include "DACSound16S.hh"
#include "MSXSwitchedDevice.hh"
#include "Ram.hh"
#include "SCC.hh"
#include "Y8950.hh"
#include "Y8950Periphery.hh"
#include "YM2151.hh"
#include "YM2413.hh"

#include "Clock.hh"
#include "DynamicClock.hh"
#include "IRQHelper.hh"
#include "Schedulable.hh"
#include "SimpleDebuggable.hh"
#include "serialize_meta.hh"

#include <array>
#include <cstdint>
#include <string>

namespace openmsx {

/** HRA!'s Y8960 sound cartridge: a Konami SCC style mapper with 128kB of RAM
  * next to the ROM, and the registers of its sound chips and digital mixer.
  * The top of Y8960Cartridge.cc has where the CPU finds them.
  */
class Y8960Cartridge final : public Rom8kBBlocks, public MSXSwitchedDevice
{
public:
	Y8960Cartridge(const DeviceConfig& config, Rom&& rom);
	~Y8960Cartridge() override;

	// MSXDevice
	void powerUp(EmuTime time) override;
	void reset(EmuTime time) override;
	[[nodiscard]] byte peekMem(uint16_t address, EmuTime time) const override;
	[[nodiscard]] byte readMem(uint16_t address, EmuTime time) override;
	[[nodiscard]] const byte* getReadCacheLine(uint16_t address) const override;
	void writeMem(uint16_t address, byte value, EmuTime time) override;
	[[nodiscard]] byte* getWriteCacheLine(uint16_t address) override;
	[[nodiscard]] byte readIO(uint16_t port, EmuTime time) override;
	[[nodiscard]] byte peekIO(uint16_t port, EmuTime time) const override;
	void writeIO(uint16_t port, byte value, EmuTime time) override;

	// MSXSwitchedDevice, the System Controller
	[[nodiscard]] uint8_t readSwitchedIO(uint16_t port, EmuTime time) override;
	[[nodiscard]] uint8_t peekSwitchedIO(uint16_t port, EmuTime time) const override;
	void writeSwitchedIO(uint16_t port, uint8_t value, EmuTime time) override;

	template<typename Archive>
	void serialize(Archive& ar, unsigned version);

private:
	/** The blocks of the digital mixer. Those up to OPM have their own
	  * volume register, the PCM and the 1-bit sound only the master volume.
	  */
	enum class Block : uint8_t { SSG, OPLL, OPL2, SCC, OPM, PCM, KEYCLICK, NUM };
	[[nodiscard]] static constexpr bool hasVolumeRegister(Block block) { return block <= Block::OPM; }

	// mapper
	[[nodiscard]] uint8_t getBank(unsigned region) const { return bankReg[region - 2]; }
	[[nodiscard]] bool isRamRegion(unsigned region) const;
	[[nodiscard]] bool isSccRegion(unsigned region) const;
	[[nodiscard]] bool isSccAddress(uint16_t address) const;
	[[nodiscard]] bool isMmioVisible() const;
	[[nodiscard]] bool isReadableMmio(uint16_t address) const;
	[[nodiscard]] unsigned getRamAddress(uint16_t address) const;
	void setBank(unsigned region, uint8_t value);
	[[nodiscard]] uint8_t peekMmio(uint16_t address, EmuTime time) const;
	void writeMmio(uint16_t address, byte value, EmuTime time);
	void writeIoEnabler1(uint8_t value);
	void writeIoEnabler2(uint8_t value);

	void loadOpllVoices();

	// sound chips, port 0 address, port 1 data
	void writeOpll(bool port, uint8_t value, EmuTime time);
	[[nodiscard]] uint8_t readOpl2(bool port, EmuTime time);
	[[nodiscard]] uint8_t peekOpl2(bool port, EmuTime time) const;
	void writeOpl2(bool port, uint8_t value, EmuTime time);
	void writeSsg(bool port, uint8_t value, EmuTime time);
	[[nodiscard]] uint8_t readOpm(bool port) const;
	void writeOpm(bool port, uint8_t value, EmuTime time);
	void writePcm(bool port, uint8_t value, EmuTime time);
	void writePpi(bool port, uint8_t value, EmuTime time);
	void setKeyclick(bool on, EmuTime time);

	// digital mixer
	void writeVolume(Block block, uint8_t value, EmuTime time);
	void writeMixer(unsigned reg, uint8_t value, EmuTime time);
	void applyVolume(Block block, EmuTime time);
	void applyVolumes(EmuTime time);
	void applyPan(unsigned reg, EmuTime time);
	void applyAll(EmuTime time);

private:
	/** The MSX-TIMER: four counters that count up to a terminal value, each
	  * with its interrupt, behind four ports:
	  *   0: register index (bits 3-2 the counter, bits 1-0 its register)
	  *   1: register data
	  *   2: interrupt flags, bit n for counter n; writing 1 clears a flag
	  *   3: write: which counter port 3 reads (0-3, anything else none);
	  *      read: that counter's count, 0xFF for none
	  * The registers of a counter:
	  *   0: bit 0 repeat, bits 6-4 resolution, bit 7 interrupt enable
	  *   1: terminal value
	  *   2: bit 0 counting, writing bit 1 clears the count
	  *   3: not there, reads 0
	  */
	class Timer
	{
	public:
		// The timer's design sheet gives 85.9MHz, but the cartridge clocks
		// it with its 42.95MHz system clock.
		static constexpr unsigned CLOCK_FREQ = 3579545 * 12;

		Timer(MSXMotherBoard& motherBoard, const std::string& name);

		void reset(EmuTime time);
		[[nodiscard]] uint8_t readPort(unsigned port, EmuTime time);
		[[nodiscard]] uint8_t peekPort(unsigned port, EmuTime time) const;
		void writePort(unsigned port, uint8_t value, EmuTime time);

		template<typename Archive>
		void serialize(Archive& ar, unsigned version);

	private:
		class Counter final : public Schedulable {
		public:
			Counter(Timer& timer, Scheduler& scheduler);

			void reset(EmuTime time);
			[[nodiscard]] uint8_t peekReg(unsigned reg) const;
			void writeReg(unsigned reg, uint8_t value, EmuTime time);
			void clearFlag(EmuTime time);
			void sync(EmuTime time);
			[[nodiscard]] uint8_t peekCount(EmuTime time) const;
			[[nodiscard]] bool peekFlag(EmuTime time) const;
			[[nodiscard]] bool flag() const { return ended; }
			[[nodiscard]] bool interrupt() const { return ended && intEnable; }

			template<typename Archive>
			void serialize(Archive& ar, unsigned version);

		private:
			void executeUntil(EmuTime time) override;
			[[nodiscard]] unsigned shift() const { return 10 + 2 * resolution; }
			[[nodiscard]] uint8_t count(uint64_t t) const { return uint8_t(t >> shift()); }
			void advance(uint64_t& t, bool& end, bool& on, uint64_t elapsed) const;
			void schedule();

			Timer& timer;
			DynamicClock clock{EmuTime::zero()};
			uint64_t ticks = 0; // since the count was last cleared
			uint8_t terminal = 0;
			uint8_t resolution = 0;
			bool repeat = false;
			bool intEnable = false;
			bool counting = false;
			bool ended = false;
		};

		void updateIrq();

		std::array<Counter, 4> counters;
		IRQHelper irq;
		uint8_t index = 0;
		uint8_t select = 0; // 4: none
	};

	/** The turboR PCM: an 8-bit DAC behind two ports, which can only be read
	  * through their memory mapped registers:
	  *   0: write: the sample
	  *      read: bits 1-0 count the ticks of the clock since the last write
	  *      that was done with bit 3 of the control clear
	  *   1: control: bit 0 the double buffer (else the single buffer),
	  *      bit 1 sound on, bit 2 the filter, bit 3 the input instead of
	  *      the samples, bit 4 hold;
	  *      read: the same, and in bit 7 the comparator for A/D conversion:
	  *      whether the level that bit 3 selects, or the one that bit 4
	  *      holds, is at least the level of the sample
	  * The double buffer passes a sample on at the next tick of a clock that
	  * runs on from the reset.
	  * While bit 1 is clear, as after a reset, the whole cartridge is silent,
	  * not only the PCM.
	  *
	  * The cartridge is meant to have the PCM of the turbo R, see
	  * MSXTurboRPCM. Its hardware has no filter: bit 2 does nothing.
	  */
	class Pcm
	{
	public:
		Pcm(const DeviceConfig& config, const std::string& name);

		void reset(EmuTime time);
		[[nodiscard]] uint8_t peekPort(bool port, EmuTime time) const;
		void writePort(bool port, uint8_t value, EmuTime time);
		void setSoftwareVolume(float volume, EmuTime time) { dac.setSoftwareVolume(volume, time); }
		[[nodiscard]] bool isMuted() const { return !(control & 0x02); }

		template<typename Archive>
		void serialize(Archive& ar, unsigned version);
		// The DAC isn't in the savestate: after loading, this puts the
		// output on it again.
		void restoreDac(EmuTime time);

	private:
		void sync(EmuTime time);
		void update(EmuTime time);
		[[nodiscard]] int16_t level(uint8_t value) const;
		[[nodiscard]] uint8_t comparatorInput(uint8_t dacValue) const;

		DACSound16S dac;
		Clock<3579545, 228> clock{EmuTime::zero()}; // 15700Hz
		// The level the double buffer takes at the next tick is written to
		// the DAC ahead. Until then, when that is and the level before it.
		EmuTime aheadTime = EmuTime::zero();
		int16_t aheadFrom = 0;
		uint8_t sample = 127;   // port 0, the first stage of the double buffer
		uint8_t buffered = 127; // the second stage
		uint8_t held = 127;     // while bit 4 of the control is set, what the comparator compares with
		uint8_t control = 0;
		uint8_t counter = 0; // port 0, as of the last sync
	};

	SCC scc;
	YM2413 opll;
	struct NoPeriphery final : Y8950Periphery {
		void write(uint4_t outputs, uint4_t values, EmuTime time) override;
		[[nodiscard]] uint4_t read(EmuTime time) override;
	} noPeriphery;
	Y8950 opl2;
	std::array<AY8910, 2> ssg;
	YM2151 opm;
	Timer timer;
	Pcm pcm;
	// The 1-bit sound: bit 7 of port C of the MSX's own PPI, the key click.
	DACSound16S keyclick;
	bool keyclickOn = false;
	// Until then a pulse goes on, even when the MSX has ended it. Not in the
	// savestate: a pulse that is loaded can come out up to 12us shorter.
	EmuTime keyclickEnd = EmuTime::zero();

	// the registers of the digital mixer, laid out as in Y8960Cartridge.cc
	std::array<uint8_t, 0x2E> mixer{};
	struct MixerDebuggable final : SimpleDebuggable {
		MixerDebuggable(MSXMotherBoard& motherBoard, const std::string& name);
		using SimpleDebuggable::read;
		using SimpleDebuggable::write;
		[[nodiscard]] uint8_t read(unsigned address) override;
		void write(unsigned address, uint8_t value, EmuTime time) override;
	} mixerDebuggable;

	Ram ram;
	std::array<uint8_t, 4> bankReg = {0, 1, 2, 3};
	bool ramEnabled = false;
	uint8_t ioEnabler1 = 0;
	uint8_t ioEnabler2 = 0;
	uint8_t opllLatch = 0;
	uint8_t opl2Latch = 0;
	uint8_t ssgLatch = 0;
	uint8_t opmLatch = 0;

	// System Controller
	bool boardSelected = false;
	bool romFunction = false;
};
SERIALIZE_CLASS_VERSION(Y8960Cartridge, 2);
SERIALIZE_CLASS_VERSION(Y8960Cartridge::Pcm, 2);

} // namespace openmsx

#endif
