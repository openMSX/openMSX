#include "V9990.hh"

#include "Display.hh"
#include "MSXCPU.hh"
#include "Reactor.hh"
#include "RendererFactory.hh"
#include "V9990Renderer.hh"

#include "narrow.hh"
#include "serialize.hh"
#include "strCat.hh"
#include "unreachable.hh"
#include "xrange.hh"

#include <algorithm>
#include <array>
#include <cassert>
#include <memory>

namespace openmsx {

static constexpr uint8_t ALLOW_READ  = 1;
static constexpr uint8_t ALLOW_WRITE = 2;
static constexpr uint8_t NO_ACCESS = 0;
static constexpr uint8_t RD_ONLY   = ALLOW_READ;
static constexpr uint8_t WR_ONLY   = ALLOW_WRITE;
static constexpr uint8_t RD_WR     = ALLOW_READ | ALLOW_WRITE;
static constexpr std::array<uint8_t, 64> regAccess = {
	WR_ONLY, WR_ONLY, WR_ONLY,          // VRAM Write Address
	WR_ONLY, WR_ONLY, WR_ONLY,          // VRAM Read Address
	RD_WR, RD_WR,                       // Screen Mode
	RD_WR,                              // Control
	RD_WR, RD_WR, RD_WR, RD_WR,         // Interrupt
	WR_ONLY,                            // Palette Control
	WR_ONLY,                            // Palette Pointer
	RD_WR,                              // Back Drop Color
	RD_WR,                              // Display Adjust
	RD_WR, RD_WR, RD_WR, RD_WR,         // Scroll Control A
	RD_WR, RD_WR, RD_WR, RD_WR,         // Scroll Control B
	RD_WR,                              // Sprite Pattern Table Address
	RD_WR,                              // LCD Control
	RD_WR,                              // Priority Control
	WR_ONLY,                            // Sprite Palette Control
	NO_ACCESS, NO_ACCESS, NO_ACCESS,    // 3x not used
	WR_ONLY, WR_ONLY, WR_ONLY, WR_ONLY, // Cmd Parameter Src XY
	WR_ONLY, WR_ONLY, WR_ONLY, WR_ONLY, // Cmd Parameter Dest XY
	WR_ONLY, WR_ONLY, WR_ONLY, WR_ONLY, // Cmd Parameter Size XY
	WR_ONLY, WR_ONLY, WR_ONLY, WR_ONLY, // Cmd Parameter Arg, LogOp, WrtMask
	WR_ONLY, WR_ONLY, WR_ONLY, WR_ONLY, // Cmd Parameter Font Color
	WR_ONLY, RD_ONLY, RD_ONLY,          // Cmd Parameter OpCode, Border X
	NO_ACCESS, NO_ACCESS, NO_ACCESS,    // registers 55-63
	NO_ACCESS, NO_ACCESS, NO_ACCESS,
	NO_ACCESS, NO_ACCESS, NO_ACCESS
};

// -------------------------------------------------------------------------
// Constructor & Destructor
// -------------------------------------------------------------------------

V9990::V9990(const DeviceConfig& config)
	: MSXDevice(config)
	, syncVSync(*this)
	, syncDisplayStart(*this)
	, syncVScan(*this)
	, syncHScan(*this)
	, syncSetMode(*this)
	, syncCmdEnd(*this)
	, v9990RegDebug(*this)
	, v9990StatusDebug(*this)
	, v9990PalDebug(*this)
	, irq(getMotherBoard(), getName() + ".IRQ")
	, paletteSnowProbe(getMotherBoard().getDebugger(), getName() + ".paletteSnow")
	, display(getReactor().getDisplay())
	, invalidRegisterReadCallback(getCommandController(),
		tmpStrCat(getName(), "_invalid_register_read_callback"),
		"Tcl proc to call when a write-only register was read from. "
		"Input: register number (0-63)",
                {}, Setting::Save::YES)
	, invalidRegisterWriteCallback(getCommandController(),
		tmpStrCat(getName(), "_invalid_register_write_callback"),
		"Tcl proc to call when a read-only register was written to. "
		"Input: register number (0-63), 8-bit data",
		{}, Setting::Save::YES)
	, vram(*this, getCurrentTime())
	, cmdEngine(*this, getCurrentTime(), display.getRenderSettings())
	, frameStartTime(getCurrentTime())
	, hScanSyncTime(getCurrentTime())
{
	// clear regs TODO find realistic init values
	setDisplayMode(calcDisplayMode());

	// initialize palette
	for (auto i : xrange(64)) {
		palette[4 * i + 0] = 0x9F;
		palette[4 * i + 1] = 0x1F;
		palette[4 * i + 2] = 0x1F;
		palette[4 * i + 3] = 0x00;
	}

	vram.setCmdEngine(cmdEngine);

	// Start with NTSC timing
	setVerticalTiming();

	// Initialise rendering system
	EmuTime time = getCurrentTime();
	createRenderer(time);

	powerUp(time);
	display.attach(*this);
}

V9990::~V9990()
{
	display.detach(*this);
}

PostProcessor* V9990::getPostProcessor() const
{
	return renderer->getPostProcessor();
}

// -------------------------------------------------------------------------
// MSXDevice
// -------------------------------------------------------------------------

void V9990::powerUp(EmuTime time)
{
	vram.clear();
	reset(time);
}

void V9990::reset(EmuTime time)
{
	syncVSync       .removeSyncPoint();
	syncDisplayStart.removeSyncPoint();
	syncVScan       .removeSyncPoint();
	syncHScan       .removeSyncPoint();
	syncSetMode     .removeSyncPoint();
	syncCmdEnd      .removeSyncPoint();

	// Clear registers / ports
	std::ranges::fill(regs, 0);
	status = 0;
	regSelect = 0xFF; // TODO check value for power-on and reset
	vramWritePtr = 0;
	vramReadPtr = 0;
	vramReadBuffer = 0;
	systemReset = false; // verified on real MSX
	setDisplayMode(calcDisplayMode());

	isDisplayArea = false;
	displayEnabled = false;
	superimposing = false;

	// Reset IRQs
	writeIO(INTERRUPT_FLAG, 0xFF, time);

	palTiming = false;
	// Reset sub-systems
	cmdEngine.sync(time);
	renderer->reset(time);
	cmdEngine.reset(time);

	// Init scheduling
	frameStart(time);
}

uint8_t V9990::readIO(uint16_t port, EmuTime time)
{
	port &= 0x0F;

	// calculate return value (mostly uses peekIO)
	uint8_t result = [&] {
		switch (port) {
		case COMMAND_DATA:
			return cmdEngine.getCmdData(time);
		case VRAM_DATA:
		case PALETTE_DATA:
		case REGISTER_DATA:
		case INTERRUPT_FLAG:
		case STATUS:
		case KANJI_ROM_0:
		case KANJI_ROM_1:
		case KANJI_ROM_2:
		case KANJI_ROM_3:
		case REGISTER_SELECT:
		case SYSTEM_CONTROL:
		default:
			return peekIO(port, time);
		}
	}();
	// TODO verify this, especially REGISTER_DATA
	if (systemReset) return result; // no side-effects

	// execute side-effects
	switch (port) {
	case VRAM_DATA:
		time = waitVRAMAccess(time);
		if (!(regs[VRAM_READ_ADDRESS_2] & 0x80)) {
			vramReadPtr = getVRAMAddr(VRAM_READ_ADDRESS_0) + 1;
			setVRAMAddr(VRAM_READ_ADDRESS_0, vramReadPtr);
			// Update read buffer. TODO: timing?
			vramReadBuffer = vram.readVRAMCPU(vramReadPtr, time);
		}
		break;

	case PALETTE_DATA:
		paletteAccess(regs[PALETTE_POINTER] >> 2, time);
		if (!(regs[PALETTE_CONTROL] & 0x10)) {
			uint8_t& palPtr = regs[PALETTE_POINTER];
			switch (palPtr & 3) {
			case 0:  palPtr += 1; break; // red
			case 1:  palPtr += 1; break; // green
			case 2:  palPtr += 2; break; // blue
			default: palPtr -= 3; break; // checked on real V9990
			}
		}
		break;

	case REGISTER_DATA:
		if (uint8_t reg = regSelect & 0x3F; !(regAccess[reg] & ALLOW_READ)) {
			invalidRegisterReadCallback.execute(reg);
		}
		if (!(regSelect & 0x40)) {
			//regSelect = ( regSelect      & 0xC0) |
			//            ((regSelect + 1) & 0x3F);
			regSelect = (regSelect + 1) & ~0x40;
		}
		break;
	}
	return result;
}

EmuTime V9990::waitVRAMAccess(EmuTime time)
{
	// The WAIT output of the V9990 (the GFX9000 connects it to the slot).
	//
	// This is NOT a description of what the chip does. It is a simple
	// model with a few numbers chosen to give about the same total delays
	// as a real GFX9000 in the tests of
	// doc/internal/v9990-vram-wait/README.md. See there for the
	// measurements, for how (in)accurate they are and for what is unknown.
	//
	// What was measured: a single access never waits. Back-to-back
	// accesses wait only in the displayed lines and (almost) only when the
	// sprites / the cursor are enabled.
	//
	// The model: in every displayed line the VRAM is busy for 'busy'
	// ticks. A CPU access in that part of the line completes at the next
	// multiple of 'slot' ticks, or at the end of the busy part. One access
	// is buffered, so the CPU only waits when it accesses the port again
	// before the previous access has completed.
	if (time < vramAccessReady) {
		getCPU().wait(vramAccessReady);
		time = vramAccessReady;
	}
	int ticks = getUCTicksThisFrame(time);
	if (displayEnabled) {
		// The measurements were made with a Z80 at 3.58MHz and are not
		// more accurate than one of its T-states, so the numbers are
		// written in that unit (12 UC ticks).
		static constexpr int T = 12;
		auto [busy, slot] = [&] {
			bool pMode = mode == one_of(V9990DisplayMode::P1, V9990DisplayMode::P2);
			if (spritesEnabled()) {
				if (pMode) {
					return std::pair{64 * T, 32 * T};
				} else if (status & 0x04) { // MCS=1 (B0, B2, B4)
					return std::pair{25 * T, 25 * T};
				} else {
					return std::pair{20 * T, 20 * T};
				}
			} else if (pMode) {
				return std::pair{19 * T, 19 * T};
			} else {
				return std::pair{0, T}; // never busy
			}
		}();
		int line = (ticks / V9990DisplayTiming::UC_TICKS_PER_LINE) % verTiming->cycle;
		int pos  = ticks % V9990DisplayTiming::UC_TICKS_PER_LINE;
		if ((line >= getTopBorder()) && (line < getBottomBorder()) && (pos < busy)) {
			ticks += std::min((pos / slot + 1) * slot, busy) - pos;
		}
	}
	vramAccessReady = frameStartTime + uint64_t(ticks);
	return time;
}

uint8_t V9990::peekIO(uint16_t port, EmuTime time) const
{
	switch (port & 0x0F) {
	case VRAM_DATA: {
		// TODO in 'systemReset' mode, this seems to hang the MSX
		// V9990 fetches from read buffer instead of directly from VRAM.
		// The read buffer is the reason why it is impossible to fill
		// vram by copying a block from "addr" to "addr+1".
		return vramReadBuffer;
	}
	case PALETTE_DATA:
		return palette[regs[PALETTE_POINTER]];

	case COMMAND_DATA:
		return cmdEngine.peekCmdData(time);

	case REGISTER_DATA:
		return readRegister(regSelect & 0x3F, time);

	case INTERRUPT_FLAG:
		return pendingIRQs;

	case STATUS:
		return peekStatus(time);
	case KANJI_ROM_1:
	case KANJI_ROM_3:
		// not used in Gfx9000
		return 0xFF; // TODO check

	case REGISTER_SELECT:
	case SYSTEM_CONTROL:
	case KANJI_ROM_0:
	case KANJI_ROM_2:
	default:
		// write-only
		return 0xFF;
	}
}

void V9990::writeIO(uint16_t port, uint8_t val, EmuTime time)
{
	port &= 0x0F;
	switch (port) {
		case VRAM_DATA: {
			// write VRAM
			if (systemReset) {
				// TODO writes in systemReset mode seem to have
				//  'some' effect but it's not immediately clear
				//  what the exact behaviour is
				return;
			}
			time = waitVRAMAccess(time);
			unsigned addr = getVRAMAddr(VRAM_WRITE_ADDRESS_0);
			vram.writeVRAMCPU(addr, val, time);
			if (!(regs[VRAM_WRITE_ADDRESS_2] & 0x80)) {
				setVRAMAddr(VRAM_WRITE_ADDRESS_0, addr + 1);
			}
			break;
		}
		case PALETTE_DATA: {
			if (systemReset) {
				// Equivalent to writing 0 and keeping palPtr = 0
				// The above interpretation makes it similar to
				// writes to REGISTER_DATA, REGISTER_SELECT.
				writePaletteRegister(0, 0, time);
				return;
			}
			uint8_t& palPtr = regs[PALETTE_POINTER];
			writePaletteRegister(palPtr, val, time);
			paletteAccess(palPtr >> 2, time);
			switch (palPtr & 3) {
				case 0:  palPtr += 1; break; // red
				case 1:  palPtr += 1; break; // green
				case 2:  palPtr += 2; break; // blue
				default: palPtr -= 3; break; // checked on real V9990
			}
			break;
		}
		case COMMAND_DATA:
			// systemReset state doesn't matter:
			//   command below has no effect in systemReset mode
			//assert(cmdEngine);
			cmdEngine.setCmdData(val, time);
			break;

		case REGISTER_DATA: {
			// write register
			if (systemReset) {
				// In systemReset mode, write has no effect,
				// but 'regSelect' is increased.
				// I don't know if write is ignored or a write
				// with val=0 is executed. Though both have the
				// same effect and the latter is more in line
				// with writes to PALETTE_DATA and
				// REGISTER_SELECT.
				val = 0;
			}
			writeRegister(regSelect & 0x3F, val, time);
			if (!(regSelect & 0x80)) {
				regSelect = ( regSelect      & 0xC0) |
				            ((regSelect + 1) & 0x3F);
			}
			break;
		}
		case REGISTER_SELECT:
			if (systemReset) {
				// Tested on real MSX. Also when no write is done
				// to this port, regSelect is not RESET when
				// entering/leaving systemReset mode.
				// This behavior is similar to PALETTE_DATA and
				// REGISTER_DATA.
				val = 0;
			}
			regSelect = val;
			break;

		case STATUS:
			// read-only, ignore writes
			break;

		case INTERRUPT_FLAG:
			// systemReset state doesn't matter:
			//   stuff below has no effect in systemReset mode
			pendingIRQs &= ~val;
			if (!(pendingIRQs & regs[INTERRUPT_0])) {
				irq.reset();
			}
			scheduleHscan(time);
			break;

		case SYSTEM_CONTROL: {
			// TODO investigate: does switching overscan mode
			//      happen at next line or next frame
			status = uint8_t((status & 0xFB) | ((val & 1) << 2));
			syncAtNextLine(syncSetMode, time);

			if (bool newSystemReset = (val & 2) != 0;
			    newSystemReset != systemReset) {
				systemReset = newSystemReset;
				if (systemReset) {
					// Enter systemReset mode
					//   Verified on real MSX: palette data
					//   and VRAM content are NOT reset.
					for (auto i : xrange(uint8_t(64))) {
						writeRegister(i, 0, time);
					}
					// TODO verify IRQ behaviour
					writeIO(INTERRUPT_FLAG, 0xFF, time);
				}
			}
			break;
		}
		case KANJI_ROM_0:
		case KANJI_ROM_1:
		case KANJI_ROM_2:
		case KANJI_ROM_3:
			// not used in Gfx9000, ignore
			break;

		default:
			// ignore
			break;
	}
}

// =========================================================================
// Private stuff
// =========================================================================

// -------------------------------------------------------------------------
// Schedulable
// -------------------------------------------------------------------------

void V9990::vramWillChange(EmuTime time)
{
	renderer->updateVRAM(time);
}

void V9990::execVSync(EmuTime time)
{
	// Transition from one frame to the next.
	// First run the command engine up to the frame boundary, so that its
	// VRAM writes are reported to the renderer within the frame they
	// belong to (even when this frame is skipped, in which case frameEnd()
	// doesn't sync VRAM).
	vram.sync(time);
	renderer->frameEnd(time);
	frameStart(time);
}

void V9990::execDisplayStart(EmuTime time)
{
	if (displayEnabled) {
		renderer->updateDisplayEnabled(true, time);
	}
	isDisplayArea = true;
}

void V9990::execVScan(EmuTime time)
{
	if (isDisplayEnabled()) {
		renderer->updateDisplayEnabled(false, time);
	}
	isDisplayArea = false;
	raiseIRQ(VER_IRQ);
}

void V9990::execHScan()
{
	raiseIRQ(HOR_IRQ);
}

void V9990::execSetMode(EmuTime time)
{
	auto newMode = calcDisplayMode();
	renderer->setDisplayMode(newMode, time);
	renderer->setColorMode(getColorMode(), time);
	setDisplayMode(newMode);
}

void V9990::execCheckCmdEnd(EmuTime time)
{
	cmdEngine.sync(time);
	scheduleCmdEnd(time); // in case of underestimation
}

void V9990::scheduleCmdEnd(EmuTime time)
{
	if (regs[INTERRUPT_0] & 4) {
		auto next = cmdEngine.estimateCmdEnd();
		if (next > time) {
			syncCmdEnd.setSyncPoint(next);
		}
	}
}

// -------------------------------------------------------------------------
// VideoSystemChangeListener
// -------------------------------------------------------------------------

void V9990::preVideoSystemChange() noexcept
{
	renderer.reset();
}

void V9990::postVideoSystemChange() noexcept
{
	EmuTime time = getCurrentTime();
	createRenderer(time);
	renderer->frameStart(time);
}

// -------------------------------------------------------------------------
// RegDebug
// -------------------------------------------------------------------------

V9990::RegDebug::RegDebug(const V9990& v9990_)
	: SimpleDebuggable(v9990_.getMotherBoard(),
	                   v9990_.getName() + " regs", "V9990 registers", 0x40)
{
}

uint8_t V9990::RegDebug::read(unsigned address, EmuTime time)
{
	const auto& v9990 = OUTER(V9990, v9990RegDebug);
	return (address < CMD_PARAM_SRC_ADDRESS_0)
	     ? v9990.regs[address]
	     : v9990.peekCmdRegister(narrow<uint8_t>(address), time);
}

void V9990::RegDebug::write(unsigned address, uint8_t value, EmuTime time)
{
	auto& v9990 = OUTER(V9990, v9990RegDebug);
	v9990.writeRegister(narrow<uint8_t>(address), value, time);
}

// -------------------------------------------------------------------------
// StatusDebug
// -------------------------------------------------------------------------

V9990::StatusDebug::StatusDebug(const V9990& v9990_)
	: SimpleDebuggable(v9990_.getMotherBoard(),
	                   v9990_.getName() + " status regs",
	                   "V9990 status port P#5 and interrupt flag port P#6, as a read would return them now.", 2)
{
}

uint8_t V9990::StatusDebug::read(unsigned address, EmuTime time)
{
	const auto& v9990 = OUTER(V9990, v9990StatusDebug);
	return (address == 0) ? v9990.peekStatus(time) : v9990.peekInterruptFlag();
}

// -------------------------------------------------------------------------
// PalDebug
// -------------------------------------------------------------------------

V9990::PalDebug::PalDebug(const V9990& v9990_)
	: SimpleDebuggable(v9990_.getMotherBoard(),
	                   v9990_.getName() + " palette",
	                   "V9990 palette (format is R, G, B, 0).", 0x100)
{
}

uint8_t V9990::PalDebug::read(unsigned address)
{
	auto& v9990 = OUTER(V9990, v9990PalDebug);
	return v9990.palette[address];
}

void V9990::PalDebug::readBlock(unsigned start, std::span<uint8_t> output)
{
	auto& v9990 = OUTER(V9990, v9990PalDebug);
	copy_to_range(std::span{v9990.palette}.subspan(start, output.size()), output);
}

void V9990::PalDebug::write(unsigned address, uint8_t value, EmuTime time)
{
	auto& v9990 = OUTER(V9990, v9990PalDebug);
	v9990.writePaletteRegister(narrow<uint8_t>(address), value, time);
}

// -------------------------------------------------------------------------
// Private methods
// -------------------------------------------------------------------------

inline unsigned V9990::getVRAMAddr(RegisterId base) const
{
	return   regs[base + 0] +
	        (regs[base + 1] << 8) +
	       ((regs[base + 2] & 0x07) << 16);
}

inline void V9990::setVRAMAddr(RegisterId base, unsigned addr)
{
	regs[base + 0] =   addr &     0xFF;
	regs[base + 1] =  (addr &   0xFF00) >> 8;
	regs[base + 2] = ((addr & 0x070000) >> 16) | (regs[base + 2] & 0x80);
	// TODO check
}

bool V9990::isRegisterReadable(uint8_t reg)
{
	return (reg < regAccess.size()) && (regAccess[reg] & ALLOW_READ);
}

bool V9990::isRegisterWritable(uint8_t reg)
{
	return (reg < regAccess.size()) && (regAccess[reg] & ALLOW_WRITE);
}

uint8_t V9990::peekCmdRegister(uint8_t reg, EmuTime time) const
{
	// The masks match V9990CmdEngine::setCmdReg().
	auto c = cmdEngine.getCmdRegs(time);
	auto lo = [](uint16_t v) { return narrow_cast<uint8_t>(v & 0xFF); };
	auto hi = [](uint16_t v, uint8_t mask) { return narrow_cast<uint8_t>((v >> 8) & mask); };
	switch (reg) {
		case 32: return lo(c.SX);      case 33: return hi(c.SX, 0x07);
		case 34: return lo(c.SY);      case 35: return hi(c.SY, 0x0F);
		case 36: return lo(c.DX);      case 37: return hi(c.DX, 0x07);
		case 38: return lo(c.DY);      case 39: return hi(c.DY, 0x0F);
		case 40: return lo(c.NX);      case 41: return hi(c.NX, 0x0F);
		case 42: return lo(c.NY);      case 43: return hi(c.NY, 0x0F);
		case 44: return c.ARG;         case 45: return c.LOG;
		case 46: return lo(c.WM);      case 47: return hi(c.WM, 0xFF);
		case 48: return lo(c.fgCol);   case 49: return hi(c.fgCol, 0xFF);
		case 50: return lo(c.bgCol);   case 51: return hi(c.bgCol, 0xFF);
		case 52: return c.CMD;
		case 53: return lo(c.borderX); case 54: return hi(c.borderX, 0x07);
		default: return 0; // R#55-R#63 don't exist
	}
}

uint8_t V9990::peekStatus(EmuTime time) const
{
	unsigned left   = getLeftBorder();
	unsigned right  = getRightBorder();
	unsigned top    = getTopBorder();
	unsigned bottom = getBottomBorder();
	unsigned ticks = getUCTicksThisFrame(time);
	unsigned x = ticks % V9990DisplayTiming::UC_TICKS_PER_LINE;
	unsigned y = ticks / V9990DisplayTiming::UC_TICKS_PER_LINE;
	bool hr = (x < left) || (right  <= x);
	bool vr = (y < top)  || (bottom <= y);

	return cmdEngine.getStatus(time) |
	       (vr ? 0x40 : 0x00) |
	       (hr ? 0x20 : 0x00) |
	       (status & 0x06);
}

uint8_t V9990::readRegister(uint8_t reg, EmuTime time) const
{
	// TODO sync(time) (if needed at all)
	if (systemReset) return 255; // verified on real MSX

	assert(reg < 64);
	if (isRegisterReadable(reg)) {
		if (reg < CMD_PARAM_BORDER_X_0) {
			return regs[reg];
		} else {
			uint16_t borderX = cmdEngine.getBorderX(time);
			return (reg == CMD_PARAM_BORDER_X_0)
			       ? narrow_cast<uint8_t>(borderX & 0xFF)
			       : narrow_cast<uint8_t>(borderX >> 8);
		}
	} else {
		return 0xFF;
	}
}

void V9990::syncAtNextLine(SyncBase& type, EmuTime time) const
{
	int line = getUCTicksThisFrame(time) / V9990DisplayTiming::UC_TICKS_PER_LINE;
	int ticks = (line + 1) * V9990DisplayTiming::UC_TICKS_PER_LINE;
	EmuTime nextTime = frameStartTime + ticks;
	type.setSyncPoint(nextTime);
}

void V9990::writeRegister(uint8_t reg, uint8_t val, EmuTime time)
{
	// Found this table by writing 0xFF to a register and reading
	// back the value (only works for read/write registers)
	static constexpr std::array<uint8_t, 32> regWriteMask = {
		0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
		0xFF, 0x87, 0xFF, 0x83, 0x0F, 0xFF, 0xFF, 0xFF,
		0xFF, 0xFF, 0xDF, 0x07, 0xFF, 0xFF, 0xC1, 0x07,
		0x3F, 0xCF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF
	};

	assert(reg < 64);
	if (!isRegisterWritable(reg)) {
		// register not writable
		invalidRegisterWriteCallback.execute(reg, val);
		return;
	}
	if (reg >= CMD_PARAM_SRC_ADDRESS_0) {
		cmdEngine.setCmdReg(reg, val, time);
		if (reg == CMD_PARAM_OPCODE) {
			scheduleCmdEnd(time);
		}
		return;
	}

	val &= regWriteMask[reg];

	// This optimization is not valid for the vertical scroll registers
	// TODO is this optimization still useful for other registers?
	//if (!change) return;

	// Perform additional tasks before new value becomes active
	// note: no update for SCROLL_CONTROL_AY1, SCROLL_CONTROL_BY1
	switch (reg) {
		case SCREEN_MODE_0:
		case SCREEN_MODE_1:
			// TODO verify this on real V9990
			syncAtNextLine(syncSetMode, time);
			break;
		case PALETTE_CONTROL:
			renderer->setColorMode(getColorMode(val), time);
			break;
		case BACK_DROP_COLOR:
			renderer->updateBackgroundColor(val & 63, time);
			break;
		case SCROLL_CONTROL_AY0:
			renderer->updateScrollAYLow(time);
			break;
		case SCROLL_CONTROL_BY0:
			renderer->updateScrollBYLow(time);
			break;
		case SCROLL_CONTROL_AX0:
		case SCROLL_CONTROL_AX1:
			renderer->updateScrollAX(time);
			break;
		case SCROLL_CONTROL_BX0:
		case SCROLL_CONTROL_BX1:
			renderer->updateScrollBX(time);
			break;
		case SCROLL_CONTROL_BY1:
			// SDA/SDB bits take effect immediately, unlike the scroll bits
			if ((regs[reg] ^ val) & 0xC0) renderer->updateLayerDisable(time);
			break;
		case DISPLAY_ADJUST:
			// TODO verify on real V9990: when exactly does a
			//  change in horizontal/vertical adjust take place
			break;
	}
	// commit the change
	regs[reg] = val;

	// Perform additional tasks after new value became active
	switch (reg) {
		case VRAM_WRITE_ADDRESS_2:
			// write pointer is only updated on R#2 write
			vramWritePtr = getVRAMAddr(VRAM_WRITE_ADDRESS_0);
			break;
		case VRAM_READ_ADDRESS_2:
			// write pointer is only updated on R#5 write
			vramReadPtr = getVRAMAddr(VRAM_READ_ADDRESS_0);
			// update read buffer immediately after read pointer changes. TODO: timing?
			vramReadBuffer = vram.readVRAMCPU(vramReadPtr, time);
			break;
		case SCREEN_MODE_0:
		case SCREEN_MODE_1:
		case CONTROL:
			// These influence the command timing
			scheduleCmdEnd(time);
			break;
		case INTERRUPT_0:
			irq.set((pendingIRQs & val) != 0);
			scheduleCmdEnd(time);
			break;
		case INTERRUPT_1:
		case INTERRUPT_2:
		case INTERRUPT_3:
			scheduleHscan(time);
			break;
	}
}

void V9990::paletteAccess(int index, EmuTime time)
{
	renderer->paletteSnow(index, time);
	if (!paletteSnowProbe.anyObservers()) return;

	// Where is the beam?
	int ticks = getUCTicksThisFrame(time);
	int x = ticks % V9990DisplayTiming::UC_TICKS_PER_LINE;
	int y = ticks / V9990DisplayTiming::UC_TICKS_PER_LINE;
	const auto& hor = getHorizontalTiming();
	const auto& ver = getVerticalTiming();
	auto visible = [](const V9990DisplayPeriod& p, int pos) {
		return (p.blank <= pos) &&
		       (pos < p.blank + p.border1 + p.display + p.border2);
	};
	if (!visible(hor, x) || !visible(ver, y)) return; // blanking: no snow

	// Does the pixel there get its color from the palette? This only
	// looks at the mode, not at the pixel itself:
	//  - in the YJKP and YUVP modes all pixels count, also those that
	//    have a YJK or YUV color,
	//  - the cursors in the other direct color modes don't count.
	bool inDisplay = displayEnabled &&
		(getLeftBorder() <= x) && (x < getRightBorder()) &&
		(getTopBorder()  <= y) && (y < getBottomBorder());
	using enum V9990ColorMode;
	bool usesPalette = inDisplay
		? (getColorMode() != one_of(BYUV, BYJK, BD16, BD8))
		: !isOverScan(); // the border has the backdrop color
	if (!usesPalette) return;

	int dx = x - getLeftBorder();
	// UCtoX() only handles positions in or right of the display area
	int px = (dx >= 0) ? UCtoX(dx, mode) : (-1 - UCtoX(-1 - dx, mode));
	paletteSnowProbe.signal(px, y - getTopBorder(), index);
}

V9990::PaletteSnowProbe::PaletteSnowProbe(Debugger& debugger_, std::string name_)
	: ProbeBase(debugger_, std::move(name_),
	            "Signals a palette access while the beam draws pixels that "
	            "use the palette: on a real V9990 that gives palette snow. "
	            "Value: {x y index}, the beam position relative to the "
	            "display area and the accessed palette entry.")
{
}

TclObject V9990::PaletteSnowProbe::getValue() const
{
	return makeTclList(x, y, index);
}

TraceValue V9990::PaletteSnowProbe::getTraceValue() const
{
	return TraceValue{tmpStrCat(x, ' ', y, ' ', index)};
}

void V9990::writePaletteRegister(uint8_t reg, uint8_t val, EmuTime time)
{
	switch (reg & 3) {
		case 0: val &= 0x9F; break;
		case 1: val &= 0x1F; break;
		case 2: val &= 0x1F; break;
		case 3: val  = 0x00; break;
	}
	palette[reg] = val;
	reg &= ~3;
	uint8_t index = reg / 4;
	bool ys = isSuperimposing() && (palette[reg] & 0x80);
	renderer->updatePalette(index, palette[reg + 0] & 0x1F, palette[reg + 1],
	                        palette[reg + 2], ys, time);
	if (index == regs[BACK_DROP_COLOR]) {
		renderer->updateBackgroundColor(index, time);
	}
}

V9990::GetPaletteResult V9990::getPalette(int index) const
{
	uint8_t r = palette[4 * index + 0] & 0x1F;
	uint8_t g = palette[4 * index + 1];
	uint8_t b = palette[4 * index + 2];
	bool ys = isSuperimposing() && (palette[4 * index + 0] & 0x80);
	return {.r = r, .g = g, .b = b, .ys = ys};
}

void V9990::createRenderer(EmuTime time)
{
	assert(!renderer);
	renderer = RendererFactory::createV9990Renderer(*this, display);
	renderer->reset(time);
}

void V9990::frameStart(EmuTime time)
{
	// Update setings that are fixed at the start of a frame
	displayEnabled = (regs[CONTROL]       & 0x80) != 0;
	palTiming      = (regs[SCREEN_MODE_1] & 0x08) != 0;
	interlaced     = (regs[SCREEN_MODE_1] & 0x02) != 0;
	scrollAYHigh   = regs[SCROLL_CONTROL_AY1];
	scrollBYHigh   = regs[SCROLL_CONTROL_BY1];
	setVerticalTiming();
	status ^= 0x02; // flip EO bit

	if (bool newSuperimposing = (regs[CONTROL] & 0x20) && externalVideoSource;
	    superimposing != newSuperimposing) {
		superimposing = newSuperimposing;
		renderer->updateSuperimposing(superimposing, time);
	}

	frameStartTime.reset(time);

	// schedule next VSYNC
	syncVSync.setSyncPoint(
		frameStartTime + V9990DisplayTiming::getUCTicksPerFrame(palTiming));

	// schedule DISPLAY_START
	syncDisplayStart.setSyncPoint(
	    frameStartTime + getTopBorder() * V9990DisplayTiming::UC_TICKS_PER_LINE);

	// schedule VSCAN
	syncVScan.setSyncPoint(
	    frameStartTime + getBottomBorder() * V9990DisplayTiming::UC_TICKS_PER_LINE);

	renderer->frameStart(time);
}

void V9990::raiseIRQ(IRQType irqType)
{
	pendingIRQs |= irqType;
	if (pendingIRQs & regs[INTERRUPT_0]) {
		irq.set();
	}
}

void V9990::setHorizontalTiming()
{
	switch (mode) {
	using enum V9990DisplayMode;
	case P1: case P2:
	case B1: case B3: case B7:
		horTiming = &V9990DisplayTiming::lineMCLK;
		break;
	case B0: case B2: case B4:
		horTiming = &V9990DisplayTiming::lineXTAL;
		break;
	case B5: case B6:
		break;
	default:
		UNREACHABLE;
	}
}

void V9990::setVerticalTiming()
{
	switch (mode) {
	using enum V9990DisplayMode;
	case P1: case P2:
	case B1: case B3: case B7:
		verTiming = isPalTiming()
		          ? &V9990DisplayTiming::displayPAL_MCLK
		          : &V9990DisplayTiming::displayNTSC_MCLK;
		break;
	case B0: case B2: case B4:
		verTiming = isPalTiming()
		          ? &V9990DisplayTiming::displayPAL_XTAL
		          : &V9990DisplayTiming::displayNTSC_XTAL;
		break;
	case B5: case B6:
		break;
	default:
		UNREACHABLE;
	}
}

V9990ColorMode V9990::getColorMode(uint8_t pal_ctrl) const
{
	using enum V9990ColorMode;
	if (!(regs[SCREEN_MODE_0] & 0x80)) {
		return BP4;
	} else {
		switch (regs[SCREEN_MODE_0] & 0x03) {
			case 0x00: return BP2;
			case 0x01: return BP4;
			case 0x02:
				switch (pal_ctrl & 0xE0) {
					case 0x00: case 0x20: return BP6;
					case 0x40: case 0x60: return BD8;
					case 0x80: return BYJK;
					case 0xA0: return BYJKP;
					case 0xC0: return BYUV;
					case 0xE0: return BYUVP;
				}
				break;
			case 0x03: return BD16;
		}
	}
	UNREACHABLE;
}

V9990ColorMode V9990::getColorMode() const
{
	return getColorMode(regs[PALETTE_CONTROL]);
}

V9990DisplayMode V9990::calcDisplayMode() const
{
	using enum V9990DisplayMode;
	switch (regs[SCREEN_MODE_0] & 0xC0) {
		case 0x00:
			return P1;
		case 0x40:
			return P2;
		case 0x80:
			if (status & 0x04) { // MCLK timing
				switch(regs[SCREEN_MODE_0] & 0x30) {
					case 0x00: return B0;
					case 0x10: return B2;
					case 0x20: return B4;
				}
			} else { // XTAL1 timing
				switch(regs[SCREEN_MODE_0] & 0x30) {
					case 0x00: return B1;
					case 0x10: return B3;
					case 0x20: return B7;
				}
			}
			break;
	}
	// invalid display mode
	return P1; // TODO Check
}

void V9990::setDisplayMode(V9990DisplayMode newMode)
{
	mode = newMode;
	setHorizontalTiming();
}

void V9990::scheduleHscan(EmuTime time)
{
	// remove pending HSCAN, if any
	if (hScanSyncTime > time) {
		syncHScan.removeSyncPoint();
		hScanSyncTime = time;
	}

	if (pendingIRQs & HOR_IRQ) {
		// flag already set, no need to schedule
		return;
	}

	int ticks = narrow<int>(frameStartTime.getTicksTill(time));
	bool perLine = regs[INTERRUPT_2] & 0x80;
	int offset = [&] {
		if (perLine) {
			// every line
			return ticks - (ticks % V9990DisplayTiming::UC_TICKS_PER_LINE);
		} else {
			// Measured on a real V9990 (PAL and NTSC): in the overscan
			// modes IL is still counted from the first line of the
			// normal display, like the cursor coordinates, not from
			// the first overscan line.
			int line = regs[INTERRUPT_1] + 256 * (regs[INTERRUPT_2] & 3) +
				   getTopBorder() + narrow<int>(getCursorYOffset());
			// Measured on a real V9990 (NTSC, R#16 = 0): IL 229, 17
			// lines after VR rises, is the last line the interrupt
			// comes on; from IL 230 on (the vertical sync, after the
			// bottom border and 4 erase lines) it never does. Here that
			// is the frame's last 4 lines, and anything past the end.
			if (line >= verTiming->cycle - 4) return -1;
			return line * V9990DisplayTiming::UC_TICKS_PER_LINE;
		}
	}();
	if (offset < 0) return; // never comes
	int mult = (status & 0x04) ? 3 : 2; // MCLK / XTAL1
	offset += (regs[INTERRUPT_3] & 0x0F) * 64 * mult;
	if (offset <= ticks) {
		offset += perLine ? V9990DisplayTiming::UC_TICKS_PER_LINE
		                  : V9990DisplayTiming::getUCTicksPerFrame(palTiming);
	}

	hScanSyncTime = frameStartTime + offset;
	syncHScan.setSyncPoint(hScanSyncTime);
}

static constexpr auto displayModeInfo = std::to_array<enum_string<V9990DisplayMode>>({
	{ "P1", V9990DisplayMode::P1 }, { "P2", V9990DisplayMode::P2 },
	{ "B0", V9990DisplayMode::B0 }, { "B1", V9990DisplayMode::B1 },
	{ "B2", V9990DisplayMode::B2 }, { "B3", V9990DisplayMode::B3 },
	{ "B4", V9990DisplayMode::B4 }, { "B5", V9990DisplayMode::B5 },
	{ "B6", V9990DisplayMode::B6 }, { "B7", V9990DisplayMode::B7 },
});
SERIALIZE_ENUM(V9990DisplayMode, displayModeInfo);

// version 1: initial version
// version 2: added systemReset
// version 3: added vramReadPtr, vramWritePtr, vramReadBuffer
// version 4: removed 'userData' from Schedulable
// version 5: added syncCmdEnd
template<typename Archive>
void V9990::serialize(Archive& ar, unsigned version)
{
	ar.template serializeBase<MSXDevice>(*this);

	if (ar.versionAtLeast(version, 4)) {
		ar.serialize("syncVSync",        syncVSync,
		             "syncDisplayStart", syncDisplayStart,
		             "syncVScan",        syncVScan,
		             "syncHScan",        syncHScan,
		             "syncSetMode",      syncSetMode);
	} else {
		Schedulable::restoreOld(ar,
			{&syncVSync, &syncDisplayStart, &syncVScan,
			 &syncHScan, &syncSetMode});
	}
	if (ar.versionAtLeast(version, 5)) {
		ar.serialize("syncCmdEnd", syncCmdEnd);
	}

	ar.serialize("displayMode", mode); // must be deserialized before cmdEngine (because it's used to restore some derived state in cmdEngine)
	ar.serialize("vram",           vram,
	             "cmdEngine",      cmdEngine,
	             "irq",            irq,
	             "frameStartTime", frameStartTime,
	             "hScanSyncTime",  hScanSyncTime);
	ar.serialize_blob("palette", palette);
	ar.serialize("status",      status,
	             "pendingIRQs", pendingIRQs);
	ar.serialize_blob("registers", regs);
	ar.serialize("regSelect",      regSelect,
	             "palTiming",      palTiming,
	             "interlaced",     interlaced,
	             "isDisplayArea",  isDisplayArea,
	             "displayEnabled", displayEnabled,
	             "scrollAYHigh",   scrollAYHigh,
	             "scrollBYHigh",   scrollBYHigh);

	if (ar.versionBelow(version, 2)) {
		systemReset = false;
	} else {
		ar.serialize("systemReset", systemReset);
	}

	if (ar.versionBelow(version, 3)) {
		vramReadPtr = getVRAMAddr(VRAM_READ_ADDRESS_0);
		vramWritePtr = getVRAMAddr(VRAM_WRITE_ADDRESS_0);
		vramReadBuffer = vram.readVRAMCPU(vramReadPtr, getCurrentTime());
	} else {
		ar.serialize("vramReadPtr",    vramReadPtr,
		             "vramWritePtr",   vramWritePtr,
		             "vramReadBuffer", vramReadBuffer);
	}

	// No need to serialize 'externalVideoSource', it will be restored when
	// the external peripheral (e.g. Video9000) is de-serialized.
	// TODO should 'superimposing' be serialized? It can't be recalculated
	// from register values (it depends on the register values at the start
	// of this frame). But it will be correct at the start of the next
	// frame. Good enough?

	if constexpr (Archive::IS_LOADER) {
		// TODO This uses 'mode' to calculate 'horTiming' and
		//      'verTiming'. Are these always in sync? Or can for
		//      example one change at any time and the other only
		//      at start of frame (or next line)? Does this matter?
		setHorizontalTiming();
		setVerticalTiming();

		renderer->reset(getCurrentTime());
	}
}
INSTANTIATE_SERIALIZE_METHODS(V9990);
REGISTER_MSXDEVICE(V9990, "V9990");

} // namespace openmsx
