// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef SCC_HH
#define SCC_HH

#include "ResampledSoundDevice.hh"

#include "Clock.hh"
#include "SimpleDebuggable.hh"
#include "Subject.hh"

#include <array>
#include <cstdint>

namespace openmsx {

class SCC;

/** Observers get notified of every register write (also the ones that are the
  * result of a reset or of a read of the deformation register). The
  * notification is sent after the write is processed. The registers have the
  * same layout in all modes, the one of the SCC+ (also used by debugRead()):
  *   0x00..0x9F  wave forms of channel 1..5 (32 bytes each)
  *   0xA0..0xA9  frequency (2 bytes per channel)
  *   0xAA..0xAE  volume
  *   0xAF        channel enable
  *   0xC0        deformation register
  * The value is the new content of the register (e.g. only the lower 4 bits of
  * a volume). Writes to a read-only wave form are not reported. In the modes
  * other than SCC+, channel 4 and 5 share their wave form: a write to it is
  * reported for both channels.
  */
using SCCRegWriteSubject  = Subject <SCC, uint8_t /*reg*/, uint8_t /*value*/, EmuTime /*time*/>;
using SCCRegWriteObserver = Observer<SCC, uint8_t /*reg*/, uint8_t /*value*/, EmuTime /*time*/>;

class SCC final : public ResampledSoundDevice
              , public SCCRegWriteSubject
{
public:
	enum class Mode : uint8_t {Real, Compatible, Plus};

	SCC(const std::string& name, const DeviceConfig& config,
	    EmuTime time, Mode mode = Mode::Real, Output output = Output::MONO);
	~SCC();

	// interaction with realCartridge
	void powerUp(EmuTime time);
	void reset(EmuTime time);
	[[nodiscard]] uint8_t readMem(uint8_t address,EmuTime time);
	[[nodiscard]] uint8_t peekMem(uint8_t address,EmuTime time) const;
	void writeMem(uint8_t address, uint8_t value, EmuTime time);
	void setMode(Mode newMode);

	// public getters for classes interested to show SCC data
	[[nodiscard]] const std::array<std::array<int8_t, 32>, 5>& getWaveData() const { return wave; }
	/** Read a register (0x00..0xFF) in the SCC+ layout, without side effects.
	  * This is what the debugger shows. */
	[[nodiscard]] uint8_t debugRead(unsigned address, EmuTime time) const;

	template<typename Archive>
	void serialize(Archive& ar, unsigned version);

private:
	// SoundDevice
	[[nodiscard]] float getAmplificationFactorImpl() const override;
	void generateChannels(std::span<float*> bufs, unsigned num) override;

	[[nodiscard]] uint8_t readWave(unsigned channel, unsigned address, EmuTime time) const;
	void writeWave(unsigned channel, unsigned address, uint8_t value, EmuTime time);
	void setDeformReg(uint8_t value, EmuTime time);
	void setDeformRegHelper(uint8_t value, EmuTime time);
	void setFreqVol(unsigned address, uint8_t value, EmuTime time);
	[[nodiscard]] uint8_t getFreqVol(unsigned address) const;

private:
	static constexpr int CLOCK_FREQ = 3579545;

	struct Debuggable final : SimpleDebuggable {
		Debuggable(MSXMotherBoard& motherBoard, const std::string& name);
		[[nodiscard]] uint8_t read(unsigned address, EmuTime time) override;
		void write(unsigned address, uint8_t value, EmuTime time) override;
	} debuggable;

	Clock<CLOCK_FREQ> deformTimer;
	Mode currentMode;

	std::array<std::array<int8_t, 32>, 5> wave;
	std::array<std::array<float, 32>, 5> volAdjustedWave; // ints stored as floats, see comment in adjust()
	std::array<unsigned, 5> incr;
	std::array<unsigned, 5> count;
	std::array<unsigned, 5> pos;
	std::array<unsigned, 5> period;
	std::array<unsigned, 5> orgPeriod;
	std::array<float, 5> out; // ints stored as floats
	std::array<uint8_t, 5> volume;
	uint8_t ch_enable;

	uint8_t deformValue;
	std::array<bool, 5> rotate;
	std::array<bool, 5> readOnly;
};

} // namespace openmsx

#endif
