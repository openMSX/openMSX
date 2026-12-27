/*
* Original copyright:
* -------------------------------------------------------------------
*    Copyright (C) 2019 Nuke.YKT
*
*    This program is free software; you can redistribute it and/or
*    modify it under the terms of the GNU General Public License
*    as published by the Free Software Foundation; either version 2
*    of the License, or (at your option) any later version.
*
*    This program is distributed in the hope that it will be useful,
*    but WITHOUT ANY WARRANTY; without even the implied warranty of
*    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
*    GNU General Public License for more details.
*
*
*     Yamaha YM2413 emulator
*     Thanks:
*         siliconpr0n.org(digshadow, John McMaster):
*             VRC VII decap and die shot.
*
*     version: 0.9
* -------------------------------------------------------------------
*
* Heavily modified by Wouter Vermaelen for use in openMSX.
*
* The most important changes are:
* - Adapt to the openMSX API (this class is directly a SoundDevice).
* - The original NukeYKT code is probably close to how the real hardware is
*   implemented, this is very useful while reverse engineering the YM2413. For
*   example it faithfully implements the YM2413 'pipeline' (how the sound
*   generation suboperations are spread over time). Though, for use in openMSX,
*   we're only interested in the final result. So as long as the generated
*   sound remains 100% identical, we're free to transform the code to a form
*   that's more suited for an efficient software implementation. Of course
*   large parts of this pipeline remain in the transformed code because it does
*   play an important role in for example the exact timing of when register
*   changes take effect. So all transformations have to be tested very
*   carefully.
* - The current code runs (on average) over 3x faster than the original, while
*   still generating identical output. This was measured/tested on a large set
*   of vgm files.
*  - TODO document better what kind of transformations were done.
*      * Emulate 18-steps at-a-time.
*      * Specialize for the common case that testMode==0 (but still have slower
*        fallback code).
*      * Move sub-operations in the pipeline (e.g. to eliminate temporary state)
*        when this doesn't have an observable effect.
*      * Lots of small tweak.
*      * Skip most of the work while the chip is idle, see isIdle().
*      * ...
*/


#ifndef YM2413_HH
#define YM2413_HH

#include "ResampledSoundDevice.hh"

#include "EmuTime.hh"
#include "SimpleDebuggable.hh"
#include "Subject.hh"
#include "TclCallback.hh"
#include "inline.hh"
#include "serialize_meta.hh"
#include "stl.hh"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace openmsx {

class YM2413;

/** Observers get notified of every register write (also the ones that are the
  * result of a reset). The notification is sent after the write is processed.
  * The register is 0x00..0x3F. A Y8960 also has the registers 0x40..0x48:
  * there the register is the full value that was written to the address port.
  */
using YM2413RegWriteSubject  = Subject <YM2413, uint8_t /*reg*/, uint8_t /*value*/, EmuTime /*time*/>;
using YM2413RegWriteObserver = Observer<YM2413, uint8_t /*reg*/, uint8_t /*value*/, EmuTime /*time*/>;

class YM2413 final : public ResampledSoundDevice
                   , public YM2413RegWriteSubject
{
public:
	/** YM2413: the MSX-MUSIC chip.
	  * Y8960: the OPLL-EX of HRA!'s Y8960 cartridge, a YM2413 with a tone set
	  *        per channel. Registers 0x40-0x48 pick, per channel, the tone
	  *        set of instruments 1-15: 0 YM2413, 1 YM2423 (OPLL-X),
	  *        2 YMF281 (OPLL-P), 3 DS1001 (VRC7).
	  */
	enum class Type : uint8_t { YM2413, Y8960 };

	/** Input clock frequency.
	  * The chip produces one sample (for each of the 9+5 channels) every 72
	  * cycles, so the native sample rate is 49716Hz. Internally those 72
	  * cycles are divided in 18 steps: the channels are calculated one after
	  * the other and a register write takes effect at one specific step.
	  * We emulate 18 steps at a time, but still take the sub-sample
	  * position of the port writes into account.
	  */
	static constexpr int CLOCK_FREQ = 3579545;

	YM2413(const std::string& name, const DeviceConfig& config,
	       Type type = Type::YM2413, Output output = Output::MONO);
	~YM2413();

	void reset(EmuTime time);

	static constexpr size_t VOICE_ROM_SIZE = 4 * (15 + 3) * 8;

	/** Replace instruments 1-15 of all 4 tone sets, only for Type::Y8960.
	  * The ROM has 15 instruments and 3 rhythm sounds per tone set, 8 bytes
	  * each: the values that registers 0x00-0x07 would have. The rhythm
	  * sounds are ignored: they're the same as those of the YM2413.
	  */
	void setVoiceRom(std::span<const uint8_t, VOICE_ROM_SIZE> rom);

	/** Write to the address port (port=0) or to the data port (port=1).
	  * A write that follows too fast after the previous one behaves like
	  * on the real chip (e.g. it corrupts the previous write).
	  */
	void writePort(bool port, uint8_t value, EmuTime time);

	/** Write a register, bypassing the timing constraints of writePort().
	  * Meant for the debugger. */
	void pokeReg(uint8_t reg, uint8_t value, EmuTime time);

	/** The real chip has no readable registers. This returns the last
	  * written values (or the default values after a reset). */
	[[nodiscard]] std::span<const uint8_t, 64> peekRegs() const;

	template<typename Archive>
	void serialize(Archive& ar, unsigned version);

	enum class EgState : uint8_t {
		attack,
		decay,
		sustain,
		release,
	};
	enum class RmNum : uint8_t {
		bd0, // cycles == 11
		hh,  //           12
		tom, //           13
		bd1, //           14
		sd,  //           15
		tc,  //           16
		NUM
	};

private:
	// SoundDevice
	void setOutputRate(unsigned hostSampleRate, double speed) override;
	void generateChannels(std::span<float*> bufs, unsigned num) override;
	[[nodiscard]] float getAmplificationFactorImpl() const override;
	[[nodiscard]] std::string getChannelDisplayName(unsigned channel) const override;

private:
	using bool_2    = std::array<bool, 2>;
	using int8_t_2  = std::array<int8_t, 2>;
	using uint8_t_2 = std::array<uint8_t, 2>;
	struct Patch {
		constexpr Patch() = default;
		constexpr Patch(uint8_t tl_, uint8_t dcm_, uint8_t fb_,
		      bool_2 am_, bool_2 vib_, bool_2 et_, bool_2 ksr_, uint8_t_2 multi_,
		      uint8_t_2 ksl_, uint8_t_2 ar_, uint8_t_2 dr_, uint8_t_2 sl_, uint8_t_2 rr_)
			: dcm(dcm_), vib(vib_), et(et_), sl(sl_) {
			setTL(tl_);
			setFB(fb_);
			setAM(0, am_[0]);
			setAM(1, am_[1]);
			setKSR(0, ksr_[0]);
			setKSR(1, ksr_[1]);
			setMulti(0, multi_[0]);
			setMulti(1, multi_[1]);
			setKSL(0, ksl_[0]);
			setKSL(1, ksl_[1]);
			setAR(0, ar_[0]);
			setAR(1, ar_[1]);
			setDR(0, dr_[0]);
			setDR(1, dr_[1]);
			setRR(0, rr_[0]);
			setRR(1, rr_[1]);
		}

		constexpr void setTL(uint8_t tl) { tl2 = 2 * tl; }
		constexpr void setFB(uint8_t fb) { fb_t = fb ? (8 - fb) : 31; }
		constexpr void setAM(int i, bool am) { am_t[i] = am ? -1 : 0; }
		constexpr void setKSR(int i, bool ksr) { ksr_t[i] = ksr ? 0 : 2; }
		constexpr void setMulti(int i, uint8_t multi) {
			constexpr std::array<uint8_t, 16> PG_MULTI = {
				1, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 20, 24, 24, 30, 30
			};
			multi_t[i] = PG_MULTI[multi];
		}
		constexpr void setKSL(int i, uint8_t ksl) { ksl_t[i] = ksl ? (3 - ksl) : 31; }
		constexpr void setAR (int i, uint8_t ar)  { ar4[i] = 4 * ar; }
		constexpr void setDR (int i, uint8_t dr)  { dr4[i] = 4 * dr; }
		constexpr void setRR (int i, uint8_t rr)  { rr4[i] = 4 * rr; }

		/** Set the fields that are in register 0x00-0x07. */
		void writeReg(uint8_t reg, uint8_t value);

		uint8_t   tl2 = 0; // multiplied by 2
		uint8_t   dcm = 0;
		uint8_t   fb_t = 31; // 0->31, 1->7, 2->6, .., 6->2, 7->1
		int8_t_2  am_t = {0, 0}; // false->0, true->-1
		bool_2    vib = {false, false};
		bool_2    et  = {false, false};
		uint8_t_2 ksr_t = {2, 2}; // 0->2, 1->0
		uint8_t_2 multi_t = {1, 1}; // transformed via PG_MULTI[]
		uint8_t_2 ksl_t = {31, 31}; // 0->31, 1->2, 2->1, 3->0
		uint8_t_2 ar4 = {0, 0}; // multiplied by 4
		uint8_t_2 dr4 = {0, 0}; // multiplied by 4
		uint8_t_2 sl  = {0, 0};
		uint8_t_2 rr4 = {0, 0}; // multiplied by 4
	};
	struct Locals {
		explicit Locals(std::span<float*, 9 + 5> out_) : out(out_) {}

		std::span<float*, 9 + 5> out;
		uint8_t rm_hh_bits = 0;
		bool use_rm_patches = false;
		bool lfo_am_car = false; // between cycle 17 and 0 'lfo_am_car' is always =0
		bool eg_timer_carry = false;
		const uint32_t* idleIncr = nullptr; // see idleSamples()
	};
	struct Write {
		uint8_t port = 0;
		uint8_t value = 0;

		template<typename Archive>
		void serialize(Archive& ar, unsigned version);
	};

private:
	template<bool TEST_MODE, bool IS_IDLE = false> NEVER_INLINE void step18(std::span<float*, 9 + 5> out,
	                                                                     const uint32_t* idleIncr = nullptr);
	template<uint32_t CYCLES, bool TEST_MODE, bool IS_IDLE> ALWAYS_INLINE void step(Locals& l);

	// Skip most of the work while the chip is idle, see isIdle().
	enum class Idle : uint8_t { NO, FROZEN, HELD };
	[[nodiscard]] Idle isIdle() const;
	template<uint32_t CYCLES> [[nodiscard]] ALWAYS_INLINE Idle idleOperator(bool use_rm_patches) const;
	void advanceCounters(unsigned k);
	NEVER_INLINE void idleSamples(std::span<float*, 9 + 5> out, unsigned num, bool allFrozen);

	template<uint32_t CYCLES>                 [[nodiscard]] ALWAYS_INLINE uint32_t phaseCalcIncrement(const Patch& patch1) const;
	template<uint32_t CYCLES>                               ALWAYS_INLINE void channelOutput(std::span<float*, 9 + 5> out, int32_t ch_out);
	template<uint32_t CYCLES>                 [[nodiscard]] ALWAYS_INLINE const Patch& preparePatch1(bool use_rm_patches) const;
	template<uint32_t CYCLES, bool TEST_MODE> [[nodiscard]] ALWAYS_INLINE uint32_t getPhase(uint8_t& rm_hh_bits);
	template<uint32_t CYCLES>                 [[nodiscard]] ALWAYS_INLINE bool keyOnEvent() const;
	template<uint32_t CYCLES>                 [[nodiscard]] ALWAYS_INLINE bool isKeyOn(bool use_rm_patches) const;
	template<uint32_t CYCLES, bool TEST_MODE>               ALWAYS_INLINE void incrementPhase(uint32_t phase_incr, bool prev_rhythm);
	template<uint32_t CYCLES>                 [[nodiscard]] ALWAYS_INLINE uint32_t getPhaseMod(uint8_t fb_t);
	template<uint32_t CYCLES>                 [[nodiscard]] ALWAYS_INLINE int32_t doOperator(bool eg_silent);
	template<uint32_t CYCLES, bool TEST_MODE> [[nodiscard]] ALWAYS_INLINE uint8_t envelopeOutput(uint32_t ksltl, int8_t am_t) const;
	template<uint32_t CYCLES>                 [[nodiscard]] ALWAYS_INLINE uint32_t envelopeKSLTL(const Patch& patch1, bool use_rm_patches) const;
	template<uint32_t CYCLES>                               ALWAYS_INLINE void envelopeTimer1();
	template<uint32_t CYCLES, bool TEST_MODE>               ALWAYS_INLINE void envelopeTimer2(bool& eg_timer_carry);
	template<uint32_t CYCLES>                 [[nodiscard]] ALWAYS_INLINE bool envelopeGenerate1();
	template<uint32_t CYCLES>                               ALWAYS_INLINE void envelopeGenerate2(const Patch& patch1, bool use_rm_patches);
	template<uint32_t CYCLES>                 [[nodiscard]] ALWAYS_INLINE uint8_t envelopeRate(const Patch& patch1, bool use_rm_patches,
	                                                                                           bool kon, bool off, EgState state_rate) const;
	template<uint32_t CYCLES, bool TEST_MODE>               ALWAYS_INLINE void doLFO(bool& lfo_am_car);
	template<uint32_t CYCLES, bool TEST_MODE>               ALWAYS_INLINE void doRhythm();
	template<uint32_t CYCLES>                               ALWAYS_INLINE void doRegWrite();
	template<uint32_t CYCLES>                               ALWAYS_INLINE void doIO();

	void resetChip();
	void setReg(uint8_t reg, uint8_t value);
	void restoreFromRegs();
	template<typename Archive> void serializeChip(Archive& ar, unsigned chipVersion);
	template<typename Archive> void serializeLegacy(Archive& ar);

	NEVER_INLINE void doRegWrite(uint8_t channel);
	             void doRegWrite(uint8_t block, uint8_t channel, uint8_t data);
	NEVER_INLINE void doIO(uint32_t cycles_plus_1, Write& write);

	void doModeWrite(uint8_t address, uint8_t value);
	void changeFnumBlock(uint32_t ch);
	[[nodiscard]] const Patch* getPatch(uint8_t channel) const;

private:
	static const std::array<Patch, 15> m_patches;
	static const std::array<std::array<Patch, 15>, 3> b_patches; // tone sets 1-3
	static const array_with_enum_index<RmNum, Patch> r_patches;

	// IO
	std::array<Write, 18> writes;
	uint8_t write_data;
	uint8_t fm_data;
	uint8_t write_address;
	uint8_t write_fm_cycle;
	bool fast_fm_rewrite;
	bool test_mode_active;

	// Envelope generator
	std::span<const uint8_t, 64> attackPtr;  // redundant: calculate from eg_timer_shift_lock, eg_timer_lock
	std::span<const uint8_t, 64> releasePtr; // redundant: calculate from eg_timer_shift_lock, eg_timer_lock, eg_counter_state
	uint32_t eg_timer;
	std::array<uint8_t, 2> eg_sl;
	std::array<uint8_t, 2> eg_out;
	uint8_t eg_counter_state; // 0..3
	uint8_t eg_timer_shift;
	uint8_t eg_timer_shift_lock;
	uint8_t eg_timer_lock;
	std::array<EgState, 18> eg_state;
	std::array<uint8_t, 18> eg_level;
	std::array<uint8_t, 2> eg_rate;
	std::array<bool, 18> eg_dokon;
	std::array<bool, 2> eg_kon;
	std::array<bool, 2> eg_off;
	bool eg_timer_shift_stop;

	// Phase generator
	std::array<uint32_t, 18> pg_phase;

	// Operator
	std::array<int16_t, 9> op_fb1;
	std::array<int16_t, 9> op_fb2;
	int16_t op_mod;
	std::array<uint16_t, 2> op_phase;

	// LFO
	uint16_t lfo_counter;
	uint16_t lfo_am_counter;
	uint8_t lfo_vib_counter;
	int8_t lfo_vib; // redundant: equal to VIB_TAB[lfo_vib_counter]
	uint8_t lfo_am_out;
	bool lfo_am_step;
	bool lfo_am_dir;

	// Register set
	std::array<uint16_t, 9> fnum;
	std::array<uint8_t, 9> block;
	std::array<uint8_t, 9> p_ksl;      // redundant: calculate from fnum[] and block[]
	std::array<uint16_t, 9> p_incr;    // redundant: calculate from fnum[] and block[]
	std::array<uint8_t, 9> p_ksr_freq; // redundant: calculate from fnum[] and block[]
	std::array<uint8_t, 9> sk_on;
	std::array<uint8_t, 9> vol8; // multiplied by 8
	std::array<uint8_t, 9> inst;
	std::array<uint8_t, 9> bank; // tone set, always 0 for Type::YM2413
	std::array<const Patch*, 9> p_inst; // redundant: calculate from inst[] and bank[]
	uint8_t rhythm;
	uint8_t testMode;
	std::array<Patch, 1 + 15> patches; // user patch (modifiable) + 15 ROM patches
	std::array<std::array<Patch, 15>, 3> bankPatches; // the ROM patches of tone sets 1-3
	std::array<uint8_t, 3> c_dcm;

	// Rhythm mode
	uint32_t rm_noise;
	uint8_t rm_tc_bits;

	int delay6;
	int delay7;
	int delay10;
	int delay11;
	int delay12;

	// Last written register values, only used for peekRegs() and to
	// restore (redundant) state when loading a savestate.
	std::array<uint8_t, 64> regs;
	uint8_t latch; // the register selected via the address port

	int allowed_offset = 0; // Hack: see comments in writePort()
	bool speedUpHack = false;
	const Type type;

	// Detection of too fast writes (only to inform the user, the effect
	// of such writes is emulated).
	TclCallback tooFastCallback;
	EmuTime nextAllowedWrite = EmuTime::zero();

	struct Debuggable final : SimpleDebuggable {
		Debuggable(MSXMotherBoard& motherBoard, const std::string& name,
		           static_string_view description);
		[[nodiscard]] uint8_t read(unsigned address) override;
		void write(unsigned address, uint8_t value, EmuTime time) override;
	} debuggable;
};
SERIALIZE_CLASS_VERSION(YM2413, 3);

} // namespace openmsx

#endif
