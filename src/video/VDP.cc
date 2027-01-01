// SPDX-License-Identifier: GPL-2.0-or-later
/*
TODO:
- Run more measurements on real MSX to find out how horizontal
  scanning interrupt really works.
  Finish model and implement it.
  Especially test this scenario:
  * IE1 enabled, interrupt occurs
  * wait until matching line is passed
  * disable IE1
  * read FH
  * read FH
  Current implementation would return FH=0 both times.
- Check how Z80 should treat interrupts occurring during DI.
- Bottom erase suspends display even on overscan.
  However, it shows black, not border color.
  How to handle this? Currently it is treated as "overscan" which
  falls outside of the rendered screen area.
*/

#include "VDP.hh"

#include "Display.hh"
#include "RenderSettings.hh"
#include "Renderer.hh"
#include "RendererFactory.hh"
#include "SpriteChecker.hh"
#include "VDPCmdEngine.hh"
#include "VDPVRAM.hh"

#include "EnumSetting.hh"
#include "HardwareConfig.hh"
#include "MSXCPU.hh"
#include "MSXException.hh"
#include "MSXMotherBoard.hh"
#include "Reactor.hh"
#include "TclObject.hh"
#include "serialize_core.hh"

#include "narrow.hh"
#include "one_of.hh"
#include "unreachable.hh"

#include <algorithm>
#include <cassert>
#include <memory>

namespace openmsx {

static uint8_t getDelayCycles(const XMLElement& devices)
{
	if (devices.findChild("T9769")) {
		// See https://github.com/openMSX/openMSX/issues/989:
		// All tested T9769 variants seem to introduce only 1 extra
		// cycle. It is currently unknown what the observable
		// differences are between the subtypes.
		return 1;
	} else if (devices.findChild("S1990")) {
		// this case is purely there for backwards compatibility for
		// turboR configs which do not have the T9769 tag yet.
		return 1;
	}
	return 0;
}

/** The delay between openMSX's port-#98 access timestamp -- the start of T2 of
  * the Z80's I/O machine cycle -- and the moment the V9938 registers the CPU's
  * VRAM request. Measured to 28.9 +- 0.2 cycles, so it could also be 28. */
static constexpr int CPU_REQUEST_DELAY = 29;

/** How far after openMSX's port-#98 read timestamp a pending VRAM read may
  * still have its access slot and be seen by that IN. The Z80 samples the data
  * bus 2.5 T-states after the start of T2 (T2, the I/O wait state, and half of
  * T3): 15 cycles. The V9938 has the byte out of the DRAM about 6 cycles into
  * the access (RAS, CAS, then two cycles to data). The difference is an
  * estimate, not a measurement; the case that matters -- the BIOS's INIR scroll
  * in TEXT2, 138 cycles per byte, where the slot table has gaps of up to 100
  * cycles -- needs 6. */
static constexpr int CPU_READ_SAMPLE_DELAY = 9;

/** A read of a status register at about the moment the VDP sets a flag in it
  * that the read clears (F in S#0, and FH in S#1 when the line interrupt is
  * enabled) loses the flag: the read returns 0 for it, the flag stays 0 and
  * there is no interrupt. This happens for reads (openMSX's I/O timestamps)
  * from 'before' VDP cycles before to 'after' VDP cycles after the moment
  * openMSX sets the flag. Measured on a V9958 (Panasonic FS-A1GT, and a
  * Philips NMS 8250 whose V9938 was replaced by a V9958) and a V9938 (Sony
  * HB-F700D), see https://github.com/openMSX/openMSX/issues/2244 and
  * doc/internal/vdp-status-race. */
struct FlagLostWindow { int before, after; };
static constexpr FlagLostWindow F_LOST_V9958 = { 7, 14};
static constexpr FlagLostWindow F_LOST_V9938 = {13, 15};
static constexpr FlagLostWindow FH_LOST      = {21,  6};

/** For the MSX1 VDPs only the width of the window was measured, with a
  * program that polls S#0 every 39-134 T-states and counts the missed frames
  * (doc/internal/vdp-status-race/msx1): about 11 VDP cycles on a TMS9928A
  * (Toshiba HX-21) and about 6 on a TMS9918A (Toshiba HX-10D) and on a
  * Toshiba T6950A (Sony HB-20P). The split in before/after is the V9938 one
  * scaled down. The TMS9929A is assumed to be like the TMS9928A, the other
  * MSX1 VDPs like the TMS9918A. */
static constexpr FlagLostWindow F_LOST_TMS9928 = { 5,  6};
static constexpr FlagLostWindow F_LOST_TMS9918 = { 3,  3};

static FlagLostWindow getFLostWindow(const VDP& vdp)
{
	if (vdp.isMSX1VDP()) {
		return vdp.hasWideFLostWindow() ? F_LOST_TMS9928 : F_LOST_TMS9918;
	}
	return vdp.hasYJK() ? F_LOST_V9958 : F_LOST_V9938;
}

/** A CPU VRAM request that would have been granted a 'tight' slot costs the
  * command engine that slot anyway, to a dummy read, if it arrives this many
  * cycles before it. */
/** The access grid switches to the display tables 162 cycles into the line
  * before the display area, which is 1368 + (202 - 162) cycles before
  * 'displayStartSyncTime', and back 162 cycles into the line after it, which is
  * (202 - 162) cycles before 'vScanSyncTime'. (Both those sync points are at
  * cycle 202 of their line, where VR flips.) */
static constexpr int SLOT_TABLE_START_LEAD = VDP::TICKS_PER_LINE + 202 - 162;
static constexpr int SLOT_TABLE_END_LEAD = 202 - 162;

static constexpr int DUMMY_WINDOW_LO = 18;
static constexpr int DUMMY_WINDOW_HI = 22;

VDP::VDP(const DeviceConfig& config)
	: MSXDevice(config)
	, syncVSync(*this)
	, syncLineCountReset(*this)
	, syncDisplayStart(*this)
	, syncSlotTableStart(*this)
	, syncSlotTableEnd(*this)
	, syncVScan(*this)
	, syncHScan(*this)
	, syncHorAdjust(*this)
	, syncSetMode(*this)
	, syncSetBlank(*this)
	, syncSetSprites(*this)
	, syncCpuVramAccess(*this)
	, syncCpuVramDummy(*this)
	, syncCmdDone(*this)
	, display(getReactor().getDisplay())
	, cmdTiming    (display.getRenderSettings().getCmdTimingSetting())
	, tooFastAccess(display.getRenderSettings().getTooFastAccessSetting())
	, vdpRegDebug      (*this)
	, vdpStatusRegDebug(*this)
	, vdpPaletteDebug  (*this)
	, vramPointerDebug (*this)
	, registerLatchStatusDebug(*this)
	, vramAccessStatusDebug(*this)
	, paletteLatchStatusDebug(*this)
	, dataLatchDebug   (*this)
	, frameCountInfo   (*this)
	, cycleInFrameInfo (*this)
	, lineInFrameInfo  (*this)
	, cycleInLineInfo  (*this)
	, msxYPosInfo      (*this)
	, msxX256PosInfo   (*this)
	, msxX512PosInfo   (*this)
	, frameStartTime(getCurrentTime())
	, irqVertical  (getMotherBoard(), getName() + ".IRQvertical",   config)
	, irqHorizontal(getMotherBoard(), getName() + ".IRQhorizontal", config)
	, lineCountResetSyncTime(getCurrentTime())
	, displayStartSyncTime(getCurrentTime())
	, slotTableStartSyncTime(getCurrentTime())
	, slotTableEndSyncTime(getCurrentTime())
	, vScanSyncTime(getCurrentTime())
	, hScanSyncTime(getCurrentTime())
	, statusReg0ReadTime(EmuTime::zero())
	, fSetTime(EmuTime::zero())
	, statusReg1ReadTime(EmuTime::zero())
	, fhSetTime(EmuTime::zero())
	, tooFastCallback(
		getCommandController(),
		getName() + ".too_fast_vram_access_callback",
		"Tcl proc called when the VRAM is read or written too fast",
		"",
		Setting::Save::YES)
	, dotClockDirectionCallback(
		getCommandController(),
		getName() + ".dot_clock_direction_callback",
		"Tcl proc called when DLCLK is set as input",
		"default_dot_clock_direction_callback",
		Setting::Save::YES)
	, cpu(getCPU()) // used frequently, so cache it
	, fixedVDPIOdelayCycles(getDelayCycles(getMotherBoard().getMachineConfig()->getConfig().getChild("devices")))
{
	// Current general defaults for saturation:
	// - Any MSX with a TMS9x18 VDP: SatPr=SatPb=100%
	// - Other machines with a TMS9x2x VDP and RGB output:
	//   SatPr=SatPr=100%, until someone reports a better value
	// - Other machines with a TMS9x2x VDP and CVBS only output:
	//   SatPr=SatPb=54%, until someone reports a better value
	// At this point we don't know anything about the connector here, so
	// only the first point can be implemented. The default default is
	// still 54, which is very similar to the old palette implementation

	int defaultSaturation = 54;

	const auto& versionString = config.getChildData("version");
	if (versionString == "TMS99X8A") version = TMS99X8A;
	else if (versionString == "TMS9918A") {
		version = TMS99X8A;
		defaultSaturation = 100;
	} else if (versionString == "TMS9928A") version = TMS99X8A;
	else if (versionString == "T6950PAL") version = T6950PAL;
	else if (versionString == "T6950NTSC") version = T6950NTSC;
	else if (versionString == "T7937APAL") version = T7937APAL;
	else if (versionString == "T7937ANTSC") version = T7937ANTSC;
	else if (versionString == "TMS91X8") version = TMS91X8;
	else if (versionString == "TMS9118") {
		version = TMS91X8;
		defaultSaturation = 100;
	} else if (versionString == "TMS9128") version = TMS91X8;
	else if (versionString == "TMS9929A") version = TMS9929A;
	else if (versionString == "TMS9129") version = TMS9129;
	else if (versionString == "V9938") version = V9938;
	else if (versionString == "V9958") version = V9958;
	else if (versionString == "YM2220PAL") version = YM2220PAL;
	else if (versionString == "YM2220NTSC") version = YM2220NTSC;
	else throw MSXException("Unknown VDP version \"", versionString, '"');

	// The TMS9928A/9929A lose the F flag in a wider window than the other
	// MSX1 VDPs (see getFLostWindow()).
	fLostWide = (versionString == one_of("TMS9928A", "TMS9929A"));

	// saturation parameters only make sense when using TMS VDPs
	if (!versionString.starts_with("TMS") &&
	    (config.findChild("saturationPr") || config.findChild("saturationPb") || config.findChild("saturation"))) {
		throw MSXException("Specifying saturation parameters only makes sense for TMS VDPs");
	}

	auto getPercentage = [&](std::string_view name, std::string_view extra, int defaultValue) {
		int result = config.getChildDataAsInt(name, defaultValue);
		if ((result < 0) || (result > 100)) {
			throw MSXException(
				"Saturation percentage ", extra, "is not in range 0..100: ", result);
		}
		return result;
	};
	int saturation = getPercentage("saturation", "", defaultSaturation);
	saturationPr   = getPercentage("saturationPr", "for Pr component ", saturation);
	saturationPb   = getPercentage("saturationPb", "for Pb component ", saturation);

	// Set up control register availability.
	static constexpr std::array<uint8_t, 32> VALUE_MASKS_MSX1 = {
		0x03, 0xFB, 0x0F, 0xFF, 0x07, 0x7F, 0x07, 0xFF  // 00..07
	};
	static constexpr std::array<uint8_t, 32> VALUE_MASKS_MSX2 = {
		0x7E, 0x7F, 0x7F, 0xFF, 0x3F, 0xFF, 0x3F, 0xFF, // 00..07
		0xFB, 0xBF, 0x07, 0x03, 0xFF, 0xFF, 0x07, 0x0F, // 08..15
		0x0F, 0xBF, 0xFF, 0xFF, 0x3F, 0x3F, 0x3F, 0xFF, // 16..23
		0,    0,    0,    0,    0,    0,    0,    0,    // 24..31
	};
	controlRegMask = isMSX1VDP() ? 0x07 : 0x3F;
	controlValueMasks = isMSX1VDP() ? VALUE_MASKS_MSX1 : VALUE_MASKS_MSX2;
	if (version == V9958) {
		// Enable V9958-specific control registers.
		controlValueMasks[25] = 0x7F;
		controlValueMasks[26] = 0x3F;
		controlValueMasks[27] = 0x07;
	}

	resetInit(); // must be done early to avoid UMRs

	// Video RAM.
	EmuTime time = getCurrentTime();
	unsigned vramSize =
		(isMSX1VDP() ? 16 : config.getChildDataAsInt("vram", 0));
	if (vramSize != one_of(16u, 64u, 128u, 192u)) {
		throw MSXException(
			"VRAM size of ", vramSize, "kB is not supported!");
	}
	vram = std::make_unique<VDPVRAM>(*this, vramSize * 1024, time);

	// Create sprite checker.
	auto& renderSettings = display.getRenderSettings();
	spriteChecker = std::make_unique<SpriteChecker>(*this, renderSettings, time);
	vram->setSpriteChecker(spriteChecker.get());

	// Create command engine.
	cmdEngine = std::make_unique<VDPCmdEngine>(*this, getCommandController());
	vram->setCmdEngine(cmdEngine.get());

	// Initialise renderer.
	createRenderer();

	// Reset state.
	powerUp(time);

	display      .attach(*this);
	cmdTiming    .attach(*this);
	tooFastAccess.attach(*this);
	update(tooFastAccess); // handles both cmdTiming and tooFastAccess
}

VDP::~VDP()
{
	tooFastAccess.detach(*this);
	cmdTiming    .detach(*this);
	display      .detach(*this);
}

void VDP::preVideoSystemChange() noexcept
{
	renderer.reset();
}

void VDP::postVideoSystemChange() noexcept
{
	createRenderer();
}

void VDP::createRenderer()
{
	renderer = RendererFactory::createRenderer(*this, display);
	// TODO: Is it safe to use frameStartTime,
	//       which is most likely in the past?
	//renderer->reset(frameStartTime.getTime());
	vram->setRenderer(renderer.get(), frameStartTime.getTime());
}

PostProcessor* VDP::getPostProcessor() const
{
	return renderer->getPostProcessor();
}

void VDP::resetInit()
{
	// note: vram, spriteChecker, cmdEngine, renderer may not yet be
	//       created at this point
	std::ranges::fill(controlRegs, 0);
	if (isVDPwithPALonly()) {
		// Boots (and remains) in PAL mode, all other VDPs boot in NTSC.
		controlRegs[9] |= 0x02;
	}
	// According to page 6 of the V9938 data book the color burst registers
	// are loaded with these values at power on.
	controlRegs[21] = 0x3B;
	controlRegs[22] = 0x05;
	// Note: frameStart is the actual place linesPerFrame is set, but it
	//       can be read before frameStart is called.
	//       TODO: Clean up initialisation sequence.
	linesPerFrame = PAL_LINES;
	displayMode.reset();
	vramPointer = 0;
	cpuVramData = 0;
	cpuVramReqIsRead = false; // avoid UMR
	cpuVramReqData = 0;
	dataLatch = 0;
	cpuExtendedVram = false;
	registerDataStored = false;
	writeAccess = false;
	paletteDataStored = false;
	blinkState = false;
	blinkCount = 0;
	horizontalAdjust = 7;
	// Placeholders until the first display line counter reset latches the
	// real values, see execLineCountReset().
	displayStart = (8 + getVerticalAdjust()
	                + ((controlRegs[9] & 0x02) ? 54 : 27)) * TICKS_PER_LINE
	             + 100 + 102;
	horizontalScanOffset = -1000 * TICKS_PER_LINE; // "never"

	// TODO: Real VDP probably resets timing as well.
	isDisplayArea = false;
	isSlotTableDisplayArea = false;
	displayEnabled = false;
	spriteEnabled = true;
	superimposing = nullptr;
	externalVideo = nullptr;

	// Init status registers.
	statusReg0 = 0x00;
	statusReg1 = (version == V9958 ? 0x04 : 0x00);
	statusReg2 = 0x0C;

	// Update IRQ to reflect new register values.
	irqVertical.reset();
	irqHorizontal.reset();

	// From appendix 8 of the V9938 data book (page 148).
	const std::array<uint16_t, 16> V9938_PALETTE = {
		0x000, 0x000, 0x611, 0x733, 0x117, 0x327, 0x151, 0x627,
		0x171, 0x373, 0x661, 0x664, 0x411, 0x265, 0x555, 0x777
	};
	// Init the palette.
	palette = V9938_PALETTE;
}

void VDP::resetMasks(EmuTime time)
{
	updateNameBase(time);
	updateColorBase(time);
	updatePatternBase(time);
	updateSpriteAttributeBase(time);
	updateSpritePatternBase(time);
	// TODO: It is not clear to me yet how bitmapWindow should be used.
	//       Currently it always spans 128K of VRAM.
	//vram->bitmapWindow.setMask(~(~0u << 17), ~0u << 17, time);
}

void VDP::powerUp(EmuTime time)
{
	vram->clear();
	reset(time);
}

void VDP::reset(EmuTime time)
{
	syncVSync        .removeSyncPoint();
	syncLineCountReset.removeSyncPoint();
	syncDisplayStart .removeSyncPoint();
	syncSlotTableStart.removeSyncPoint();
	syncSlotTableEnd .removeSyncPoint();
	syncVScan        .removeSyncPoint();
	syncHScan        .removeSyncPoint();
	syncHorAdjust    .removeSyncPoint();
	syncSetMode      .removeSyncPoint();
	syncSetBlank     .removeSyncPoint();
	syncSetSprites   .removeSyncPoint();
	syncCpuVramAccess.removeSyncPoint();
	syncCpuVramDummy .removeSyncPoint();
	syncCmdDone      .removeSyncPoint();
	pendingCpuAccess = false;
	previousCpuSlot = EmuTime::zero();
	previousCpuSlotIsLate = false;
	secondCpuSlot = EmuTime::infinity();
	tmsOwedIncrements = 0;
	tmsLastWriteAddr = -1;
	tmsEmptyAccess = false;

	// Reset subsystems.
	cmdEngine->sync(time);
	resetInit();
	spriteChecker->reset(time);
	cmdEngine->reset(time);
	renderer->reInit();

	// Tell the subsystems of the new mask values.
	resetMasks(time);

	// Init scheduling.
	frameCount = -1;
	frameStartTime.reset(time); // no previous frame to carry over from
	frameStart(time);
	assert(frameCount == 0);
}

void VDP::execVSync(EmuTime time)
{
	// This frame is finished.
	// Inform VDP subcomponents.
	// TODO: Do this via VDPVRAM?
	renderer->frameEnd(time);
	spriteChecker->frameEnd(time);

	if (isFastBlinkEnabled()) {
		// adjust blinkState and blinkCount for next frame
		auto next = calculateLineBlinkState(getLinesPerFrame());
		blinkState = next.state;
		blinkCount = next.count;
	}

	// Finish the previous frame, because access-slot calculations work within a frame.
	cmdEngine->sync(time);

	// Start next frame.
	frameStart(time);
}

void VDP::setSlotTableDisplayArea(bool enabled, EmuTime time)
{
	if (isSlotTableDisplayArea == enabled) return;
	// A command must not use the new grid for the accesses it still owes on
	// the old one.
	if (displayEnabled) cmdEngine->sync(time);
	isSlotTableDisplayArea = enabled;
}

void VDP::execDisplayStart(EmuTime time)
{
	// The access grid normally switched over a line ago. It can still be off
	// if the display start moved inside that line, because then the sync
	// point that switches it was rescheduled into the past.
	setSlotTableDisplayArea(true, time);

	// Display area starts here, unless we're doing overscan and it
	// was already active.
	if (!isDisplayArea) {
		if (displayEnabled) {
			vram->updateDisplayEnabled(true, time);
		}
		isDisplayArea = true;
	}
}

void VDP::execSlotTableStart(EmuTime time)
{
	// The VDP starts fetching the sprite data of the first display line here,
	// and the access grid follows the fetching rather than the display.
	setSlotTableDisplayArea(true, time);
}

void VDP::execSlotTableEnd(EmuTime time)
{
	setSlotTableDisplayArea(false, time);
}

void VDP::execVScan(EmuTime time)
{
	// Same the other way round: the grid normally switched back 40 cycles
	// ago. (In overscan this is not reached at all, and the grid correctly
	// stays on across the frame boundary.)
	setSlotTableDisplayArea(false, time);

	// VSCAN is the end of display.
	// This will generate a VBLANK IRQ. Typically MSX software will
	// poll the keyboard/joystick on this IRQ. So now is a good
	// time to also poll for host events.
	getReactor().enterMainLoop();

	if (isDisplayEnabled()) {
		vram->updateDisplayEnabled(false, time);
	}
	isDisplayArea = false;

	// Vertical scanning occurs, unless S#0 was read just before.
	if ((time - statusReg0ReadTime) >= VDPClock::duration(getFLostWindow(*this).before)) {
		statusReg0 |= 0x80;
		fSetTime = time;
		if (controlRegs[1] & 0x20) {
			irqVertical.set();
		}
	}
}

void VDP::execHScan(EmuTime time)
{
	// Horizontal scanning occurs, unless S#1 was read just before.
	if ((controlRegs[0] & 0x10) &&
	    ((time - statusReg1ReadTime) >= VDPClock::duration(FH_LOST.before))) {
		irqHorizontal.set();
		fhSetTime = time;
	}
}

void VDP::execHorAdjust(EmuTime time)
{
	int newHorAdjust = ((controlRegs[18] & 0x0F) ^ 0x07) + getYjkAdjust();
	renderer->updateHorizontalAdjust(newHorAdjust, time);
	horizontalAdjust = newHorAdjust;
	// FH moves with the adjust, as HR does.
	scheduleHScan(time);
}

int VDP::getScrollBurstTicks(EmuTime time) const
{
	// The new value is used from the first 8-pixel group that starts at
	// least "lead" ticks after the write (the burst for that group is fetched
	// ahead of the beam). YJK delays the pixels by 4 more, not the fetch,
	// so there the group comes that much later after the write.
	int lead = 16 + getYjkAdjust() * 4;
	static constexpr int GROUP = 8 * 4; // 8 pixels of 4 ticks
	if (!isDisplayEnabled() || !getDisplayMode().isBitmapMode()) return -1;
	int ticks = getTicksThisFrame(time);
	int lineStart = ticks - ticks % TICKS_PER_LINE;
	int x = ticks - lineStart - getLeftSprites(); // ticks into display
	if (x + lead <= 0) return -1;
	return lineStart + getLeftSprites() + (x + lead + GROUP - 1) / GROUP * GROUP;
}

void VDP::execSetMode(EmuTime time)
{
	updateDisplayMode(
		DisplayMode(controlRegs[0], controlRegs[1], controlRegs[25]),
		getCmdBit(),
		time);
}

void VDP::execSetBlank(EmuTime time)
{
	bool newDisplayEnabled = (controlRegs[1] & 0x40) != 0;
	if (isDisplayArea) {
		vram->updateDisplayEnabled(newDisplayEnabled, time);
	}
	displayEnabled = newDisplayEnabled;
}

void VDP::execSetSprites(EmuTime time)
{
	bool newSpriteEnabled = (controlRegs[8] & 0x02) == 0;
	vram->updateSpritesEnabled(newSpriteEnabled, time);
	spriteEnabled = newSpriteEnabled;
}

void VDP::execCpuVramAccess(EmuTime time)
{
	pendingCpuAccess = false;
	executeCpuVramAccess(time);
	if (secondCpuSlot != EmuTime::infinity()) [[unlikely]] {
		// A request accepted just before this access now gets its turn.
		cpuVramReqIsRead = secondCpuVramReqIsRead;
		cpuVramReqData = secondCpuVramReqData;
		pendingCpuAccess = true;
		syncCpuVramAccess.setSyncPoint(secondCpuSlot);
		secondCpuSlot = EmuTime::infinity();
	}
}

void VDP::execSyncCmdDone(EmuTime time)
{
	cmdEngine->sync(time);
}

// The vertical timing of the V9938 hangs off one display line counter. It is
// reset once per frame, in the top border, when the raster line plus the
// vertical adjust equals 15 (so at line 8 + getVerticalAdjust()), to a
// negative value that depends on the 50/60Hz and 192/212-lines bits of R#9
// *as they are at that moment*. From there it counts up once per line:
//  - display starts when it reaches 0,
//  - the display area ends when it equals 192 or 212, compared against R#9
//    bit 7 as it is then (so if the bit is changed after the counter passed
//    the new value the display simply does not end: overscan),
//  - the line interrupt fires when it equals R#19 - R#23.
// Nothing about it changes until the next reset, so it keeps counting into
// the top border of the next frame.
// This was measured on FS-A1GT and FS-A1ST with the test program from PR
// #2191, and matches the V9958 die-shot reconstruction (IKA9958_st.sv,
// "vertical-auxiliary counter") in https://github.com/ika-musume/IKA9958.
void VDP::scheduleLineCountReset(EmuTime time)
{
	// The reset happens at the start of the processing of the line, see
	// syncAtNextLine().
	int ticks = (8 + getVerticalAdjust()) * TICKS_PER_LINE
	          + 144 + (getTimingAdjust() - 7) * 4;
	EmuTime resetTime = frameStartTime + ticks;
	if (resetTime <= time) {
		// Moved behind us by an adjust change. If a reset is still
		// pending at its old position, leave it there.
		// (The real chip would then skip the reset for this frame,
		// not emulated.)
		return;
	}
	if (lineCountResetSyncTime > time) {
		syncLineCountReset.removeSyncPoint();
	}
	lineCountResetSyncTime = resetTime;
	syncLineCountReset.setSyncPoint(resetTime);
}

void VDP::execLineCountReset(EmuTime time)
{
	// Remove pending DISPLAY_START sync point, if any.
	if (displayStartSyncTime > time) {
		syncDisplayStart.removeSyncPoint();
	}
	if (slotTableStartSyncTime > time) {
		syncSlotTableStart.removeSyncPoint();
	}

	// Display line zero moves here. In overscan the display is still on,
	// so render and check sprites up to this point against the old one.
	renderer->updateLineZero(time);
	spriteChecker->sync(time);

	// Lines from the reset to display line zero, i.e. minus the value the
	// counter is reset to:
	//   60Hz: 17 (212 lines) or 27 (192 lines)
	//   50Hz: 44 (212 lines) or 54 (192 lines)
	int linesToDisplay = ((controlRegs[9] & 0x02) ? 44 : 17)
	                   + ((controlRegs[9] & 0x80) ?  0 : 10);
	int resetLine = getTicksThisFrame(time) / TICKS_PER_LINE;
	displayStart =
		(resetLine + linesToDisplay) * TICKS_PER_LINE
		+ 100 + 102; // VR flips at start of left border
	displayStartSyncTime = frameStartTime + displayStart;
	syncDisplayStart.setSyncPoint(displayStartSyncTime);

	// The access grid switches over 162 cycles into the line before this one.
	slotTableStartSyncTime = displayStartSyncTime -
	                         VDPClock::duration(SLOT_TABLE_START_LEAD);
	if (slotTableStartSyncTime > time) {
		syncSlotTableStart.setSyncPoint(slotTableStartSyncTime);
	}

	// HSCAN and VSCAN are relative to display start.
	scheduleHScan(time);
	scheduleVScan(time);
}

void VDP::scheduleVScan(EmuTime time)
{
	// Remove pending VSCAN sync point, if any.
	if (vScanSyncTime > time) {
		syncVScan.removeSyncPoint();
		//cerr << "removing predicted VSCAN sync point\n";
	}
	if (slotTableEndSyncTime > time) {
		syncSlotTableEnd.removeSyncPoint();
	}

	// Display end is where the display line counter equals the number of
	// lines selected by R#9 bit 7 as it is right now.
	int offset = displayStart + getNumberOfLines() * TICKS_PER_LINE;
	if (offset < 0) {
		// That moment lies before this frame (the counter is still the
		// previous frame's), so there is no display end until the next
		// counter reset schedules one.
		vScanSyncTime = slotTableEndSyncTime = time;
		return;
	}
	vScanSyncTime = frameStartTime + offset;

	// Register new VSCAN sync point. If the counter already passed the
	// value there is none this frame: overscan.
	if (vScanSyncTime > time) {
		syncVScan.setSyncPoint(vScanSyncTime);
		//cerr << "inserting new VSCAN sync point\n";
	}

	// The access grid switches back 162 cycles into the line after this one.
	slotTableEndSyncTime = vScanSyncTime - VDPClock::duration(SLOT_TABLE_END_LEAD);
	if (slotTableEndSyncTime > time) {
		syncSlotTableEnd.setSyncPoint(slotTableEndSyncTime);
	}
}

void VDP::scheduleHScan(EmuTime time)
{
	// Remove pending HSCAN sync point, if any.
	if (hScanSyncTime > time) {
		syncHScan.removeSyncPoint();
		hScanSyncTime = time;
	}

	// The match is where the display line counter equals R#19 - R#23. The
	// counter started at 'displayStart' and keeps counting until the next
	// reset, so the match sits at a fixed distance from the display start,
	// possibly in the top border of the next frame. If that moment lies at
	// or after the next reset, the counter never gets there.
	horizontalScanOffset = displayStart - (100 + 102)
		+ ((controlRegs[19] - controlRegs[23]) & 0xFF) * TICKS_PER_LINE
		+ getTimingRightBorder();
	if (horizontalScanOffset < 0) {
		// Before this frame, so already behind us. (Possible while the
		// counter is still the previous frame's.)
		return;
	}
	EmuTime matchTime = frameStartTime + horizontalScanOffset;
	EmuTime nextResetTime = (time < lineCountResetSyncTime)
		? lineCountResetSyncTime
		// Assumes the adjust and 50/60Hz settings don't change before
		// then. Close enough.
		: lineCountResetSyncTime + VDPClock::duration(getTicksPerFrame());
	if (matchTime >= nextResetTime) {
		// This is one way to say "never".
		horizontalScanOffset = -1000 * TICKS_PER_LINE;
		return;
	}

	// Register new HSCAN sync point if interrupt is enabled.
	if ((controlRegs[0] & 0x10) && (matchTime > time)) {
		hScanSyncTime = matchTime;
		syncHScan.setSyncPoint(hScanSyncTime);
	}
}

// TODO: inline?
// TODO: Is it possible to get rid of this routine and its sync point?
//       VSYNC, HSYNC and DISPLAY_START could be scheduled for the next
//       frame when their callback occurs.
//       But I'm not sure how to handle the PAL/NTSC setting (which also
//       influences the frequency at which E/O toggles).
void VDP::frameStart(EmuTime time)
{
	++frameCount;

	// Toggle E/O.
	// Actually this should occur half a line earlier,
	// but for now this is accurate enough.
	statusReg2 ^= 0x02;

	// The new field's length as NT selects now; an NT write later in the
	// field can still change it (see changeRegister()).
	linesPerFrame = (controlRegs[9] & 0x02) ? PAL_LINES : NTSC_LINES;

	// Not sure this is how real MSX does it, but close enough for now.
	// TODO: Interlace is effectuated in border height, according to
	//       the data book. Exactly when is the fixation point?
	interlaced = !isFastBlinkEnabled() && ((controlRegs[9] & 0x08) != 0);

	// Blinking.
	if ((blinkCount != 0) && !isFastBlinkEnabled()) { // counter active?
		blinkCount--;
		if (blinkCount == 0) {
			renderer->updateBlinkState(!blinkState, time);
			blinkState = !blinkState;
			blinkCount = (blinkState
				? controlRegs[13] >> 4 : controlRegs[13] & 0x0F) * 10;
		}
	}

	// TODO: Presumably this is done here
	// Note that if superimposing is enabled but no external video
	// signal is provided then the VDP stops producing a signal
	// (at least on an MSX1, VDP(0)=1 produces "signal lost" on my
	// monitor)
	if (const RawFrame* newSuperimposing = (controlRegs[0] & 1) ? externalVideo : nullptr;
	    superimposing != newSuperimposing) {
		superimposing = newSuperimposing;
		renderer->updateSuperimposing(superimposing, time);
	}

	// The display line counter does not notice the frame boundary: it
	// keeps counting from the previous frame's display start until this
	// frame's reset (see execLineCountReset()). Keep 'displayStart' and
	// 'horizontalScanOffset' pointing at the same moments, now expressed
	// relative to the new frame start.
	int elapsed = getTicksThisFrame(time);
	displayStart -= elapsed;
	horizontalScanOffset -= elapsed;

	// Schedule next VSYNC.
	frameStartTime.reset(time);
	syncVSync.setSyncPoint(frameStartTime + getTicksPerFrame());
	// Schedule the display line counter reset in the top border, which in
	// turn schedules DISPLAY_START, VSCAN and HSCAN.
	scheduleLineCountReset(time);

	// Inform VDP subcomponents.
	// TODO: Do this via VDPVRAM?
	renderer->frameStart(time);
	spriteChecker->frameStart(time);

	/*
	   cout << "--> frameStart = " << frameStartTime
		<< ", frameEnd = " << (frameStartTime + getTicksPerFrame())
		<< ", hscan = " << hScanSyncTime
		<< ", displayStart = " << displayStart
		<< ", timing: " << (isPalTiming() ? "PAL"sv : "NTSC"sv)
		<< "\n";
	*/
}

// The I/O functions.

void VDP::writeIO(uint16_t port, uint8_t value, EmuTime time_)
{
	EmuTime time = time_;
	// This is the (fixed) delay from
	// https://github.com/openMSX/openMSX/issues/563 and
	// https://github.com/openMSX/openMSX/issues/989
	// It seems to originate from the T9769x and for x=C the delay is 1
	// cycle and for other x it seems the delay is 2 cycles
	if (fixedVDPIOdelayCycles > 0) {
		time = cpu.waitCyclesZ80(time, fixedVDPIOdelayCycles);
	}

	assert(isInsideFrame(time));
	switch (port & (isMSX1VDP() ? 0x01 : 0x03)) {
	case 0: // VRAM data write
		vramWrite(value, time);
		registerDataStored = false;
		break;
	case 1: // Register or address write
		if (registerDataStored) {
			if (value & 0x80) {
				if (!(value & 0x40) || isMSX1VDP()) {
					// Register write.
					changeRegister(
						value & controlRegMask,
						dataLatch,
						time);
				} else {
					// TODO what happens in this case?
					// it's not a register write because
					// that breaks "SNOW26" demo
				}
				if (isMSX1VDP()) {
					// For these VDPs the VRAM pointer is modified when
					// writing to VDP registers. Without this some demos won't
					// run as on real MSX1, e.g. Planet of the Epas, Utopia and
					// Waves 1.2. Thanks to dvik for finding this out.
					// See also below about not using the latch on MSX1.
					// Set read/write address.
					vramPointer = (value << 8 | (vramPointer & 0xFF)) & 0x3FFF;
				}
			} else {
				// Set read/write address.
				writeAccess = value & 0x40;
				vramPointer = (value << 8 | dataLatch) & 0x3FFF;
				if (!(value & 0x40)) {
					// Read ahead.
					(void)vramRead(time);
				}
			}
			registerDataStored = false;
		} else {
			// Note: on MSX1 there seems to be no
			// latch used, but VDP address writes
			// are done directly.
			// Thanks to hap for finding this out. :)
			if (isMSX1VDP()) {
				vramPointer = (vramPointer & 0x3F00) | value;
			}
			dataLatch = value;
			registerDataStored = true;
		}
		break;
	case 2: // Palette data write
		if (paletteDataStored) {
			unsigned index = controlRegs[16];
			uint16_t grb = ((value << 8) | dataLatch) & 0x777;
			setPalette(index, grb, time);
			controlRegs[16] = (index + 1) & 0x0F;
			paletteDataStored = false;
		} else {
			dataLatch = value;
			paletteDataStored = true;
		}
		break;
	case 3: { // Indirect register write
		dataLatch = value;
		// TODO: What happens if reg 17 is written indirectly?
		//fprintf(stderr, "VDP indirect register write: %02X\n", value);
		uint8_t regNr = controlRegs[17];
		changeRegister(regNr & 0x3F, value, time);
		if ((regNr & 0x80) == 0) {
			// Auto-increment.
			controlRegs[17] = (regNr + 1) & 0x3F;
		}
		break;
	}
	}
}

std::string_view VDP::getVersionString() const
{
	// Add VDP type from the config. An alternative is to convert the
	// 'version' enum member into some kind of string, but we already
	// parsed that string to become this version enum value. So whatever is
	// in there, it makes sense. So we can just as well return that then.
	const auto* vdpVersionString = getDeviceConfig().findChild("version");
	assert(vdpVersionString);
	return vdpVersionString->getData();
}

void VDP::getExtraDeviceInfo(TclObject& result) const
{
	result.addDictKeyValues("version", getVersionString());
}

uint8_t VDP::peekRegister(unsigned address, EmuTime time) const
{
	if (address < 0x20) {
		return controlRegs[address];
	} else if (address < 0x2F) {
		return cmdEngine->peekCmdReg(narrow<uint8_t>(address - 0x20), time);
	} else {
		return 0xFF;
	}
}

void VDP::setPalette(unsigned index, uint16_t grb, EmuTime time)
{
	if (palette[index] != grb) {
		renderer->updatePalette(index, grb, time);
		palette[index] = grb;
	}
}

void VDP::vramWrite(uint8_t value, EmuTime time)
{
	scheduleCpuVramAccess(false, value, time);
}

uint8_t VDP::vramRead(EmuTime time)
{
	if (pendingCpuAccess) [[unlikely]] {
		if (allowTooFastAccess) {
			// In this mode no access may be lost, so a read has to see
			// the result of the access before it even when that access
			// has not had its slot yet.
			flushCpuVramAccesses(time);
		} else if (cpuVramReqIsRead &&
		           (*syncCpuVramAccess.isPending() <=
		            (time + VDPClock::duration(CPU_READ_SAMPLE_DELAY)))) {
			// The read before this one has its slot only just after
			// 'time', but still before the Z80 samples the data bus, so
			// this IN does see its result.
			syncCpuVramAccess.removeSyncPoint();
			execCpuVramAccess(time);
		}
	}
	// Return the result from a previous read.
	uint8_t result = cpuVramData;

	uint8_t dummy = 0;
	scheduleCpuVramAccess(true, dummy, time); // schedule next read
	return result;
}

void VDP::scheduleCpuVramAccess(bool isRead, uint8_t write, EmuTime time)
{
	// Tested on real V9938: 'cpuVramData' is shared between read and write.
	// E.g. OUT (#98),A followed by IN A,(#98) returns the just written value.
	// It is written by the port access itself, so also by a request that the
	// VDP goes on to lose.
	if (!isRead) cpuVramData = write;

	if (isMSX1VDP()) {
		scheduleTMS99x8VramAccess(isRead, time);
	} else {
		scheduleV99x8VramAccess(isRead, time);
	}
}

void VDP::scheduleTMS99x8VramAccess(bool isRead, EmuTime time)
{
	if (pendingCpuAccess) [[unlikely]] {
		if (!allowTooFastAccess) {
			// The old request has been overwritten by the new request!
			tooFastCallback.execute();
			// Measured on a Toshiba HX-21 (Texas TMS9928A), see
			//    doc/internal/tms99x8-too-fast-writes/README.md
			// The waiting write is done with the new data, but the VRAM
			// pointer still advances for both: one byte is wrong, the
			// next address is left unwritten, and all later bytes are
			// in place. (The Toshiba chips behave differently, see
			// below.)
			// Reads, measured on a Toshiba HX-10D (see the same
			// README): when the waiting read is about to get its slot
			// it is still done, one address further, and the pointer
			// advances for both: the CPU gets one byte twice and
			// misses one. Earlier than that the new read simply
			// replaces the waiting one, and all later bytes arrive one
			// read late.
			if (hasTexasWriteTiming() && (isRead == cpuVramReqIsRead)) {
				if (!isRead ||
				    (time <= tmsPendingSlot &&
				     VDPClock(time).getTicksTill(tmsPendingSlot) < TMS_READ_COMMIT_WINDOW)) {
					++tmsOwedIncrements;
				}
			}
			// On the Toshiba T6950 (see below) the new request simply
			// replaces the waiting one. A waiting 'empty' access becomes
			// a normal one.
			tmsEmptyAccess = false;
			cpuVramReqIsRead = isRead;
			cpuVramReqData = cpuVramData;
			return;
		}
		// In 'ignore' mode no access may be lost, so give the one that is
		// still waiting its turn now. (And don't report it: this mode is
		// selected precisely to not care.)
		flushCpuVramAccesses(time);
	}

	// For TMS99x8 the situation is less clear than for V99x8, see
	//    doc/internal/vdp-vram-timing/vdp-timing-2.html
	// Additional measurements(*) show that picking either 8 or 9
	// TMS cycles (equivalent to 32 or 36 V99x8 cycles) gives the
	// same result as on a real MSX. This corresponds to
	// respectively 1.49us or 1.68us, the TMS documentation
	// specifies 2us for this value.
	//  (*) In this test we did a lot of OUT operations (writes to
	//  VRAM) that are exactly N cycles apart. After the writes we
	//  detect whether all were successful by reading VRAM
	//  (slowly). We vary N and found that you get corruption for
	//  N<=26 cycles, but no corruption occurs for N>=27. This test
	//  was done in screen 2 with 4 sprites visible on one line
	//  (though the sprites did not seem to make a difference).
	// So this test could not decide between 8 or 9 TMS cycles.
	// To be on the safe side we picked 8.
	//
	// Update: 8 cycles (Delta::D32) causes corruption in
	// 'Chase HQ', see
	//    http://www.msx.org/forum/msx-talk/openmsx/openmsx-about-release-testing-help-wanted
	// lowering it to 7 cycles seems fine. TODO needs more
	// investigation. (Just guessing) possibly there are
	// other variables that influence the exact timing (7
	// vs 8 cycles).
	//
	// Update 2: on the HX-21 a second pattern shows up as often as the
	// one above: one byte is wrong (it holds the next value) and nothing
	// is left unwritten. So a write that arrives shortly after the
	// previous one went to VRAM still changes that byte, and is then done
	// normally at the next address. The length of this window was fitted
	// to the number of wrong bytes per 1024 writes on the real machine,
	// see doc/internal/tms99x8-too-fast-writes/README.md.
	if (hasTexasWriteTiming() && !isRead && !allowTooFastAccess &&
	    (tmsLastWriteAddr >= 0) && (tmsLastWriteTime <= time) &&
	    (VDPClock(tmsLastWriteTime).getTicksTill(time) < TMS_LATE_WRITE_WINDOW)) {
		tooFastCallback.execute();
		vram->cpuWrite(tmsLastWriteAddr, cpuVramData, time);
	}

	// Update 3: Toshiba T6950, measured on a Sony HB-20P with isolated
	// pairs of writes that can be placed inside the line, see
	//    doc/internal/t6950-vram-timing/README.md
	// The chip has its own slots (see slotsT6950Gfx12) and three rules:
	//  1. A request must arrive T6950_SETUP_TIME ticks before a slot to
	//     use it.
	//  2. A request that arrives while the previous one is still waiting
	//     replaces it (see above).
	//  3. An access lasts T6950_ACCESS_TIME ticks. A write that arrives
	//     in that time puts its data in the address being accessed, and
	//     its own access, at the next slot, is 'empty': the pointer
	//     advances but nothing is stored. An empty access is an access
	//     too.
	// These rules are for writes. Reads were measured too (vramtest5):
	// they fail at 18 and 23 T-states and not from 25 T-states on, which
	// is what the code below already gives, so reads are not changed.
	// The T7937A was not measured and is assumed to behave like the
	// T6950.
	if (hasToshibaVramTiming() && !isRead && !allowTooFastAccess) {
		if ((tmsLastWriteAddr >= 0) && (tmsLastWriteTime <= time) &&
		    (VDPClock(tmsLastWriteTime).getTicksTill(time) < T6950_ACCESS_TIME)) {
			tooFastCallback.execute();
			vram->cpuWrite(tmsLastWriteAddr, cpuVramData, time);
			tmsEmptyAccess = true;
		}
		tmsLastWriteAddr = -1;
		cpuVramReqIsRead = false;
		cpuVramReqData = cpuVramData;
		pendingCpuAccess = true;
		syncCpuVramAccess.setSyncPoint(getAccessSlot(
			time + VDPClock::duration(T6950_SETUP_TIME),
			VDPAccessSlots::Delta::D0));
		return;
	}
	tmsLastWriteAddr = -1;

	cpuVramReqIsRead = isRead;
	cpuVramReqData = cpuVramData;
	pendingCpuAccess = true;
	// Update 4: reads on the Texas chips still fail at 25 T-states (3% of
	// them) and not at 26. This needs a slightly longer delay than for
	// writes, fitted to the number of wrong bytes on the real machine.
	if (isRead && hasTexasWriteTiming() && !allowTooFastAccess) {
		time += VDPClock::duration(TMS_READ_EXTRA_DELAY);
	}
	tmsPendingSlot = getAccessSlot(time, VDPAccessSlots::Delta::CPU_28);
	syncCpuVramAccess.setSyncPoint(tmsPendingSlot);
}

void VDP::scheduleV99x8VramAccess(bool isRead, EmuTime time)
{
	// The V9938 does not see the request at 'time': that is the start of T2
	// of the Z80's I/O machine cycle, while /CSW only rises 3 T-states later.
	// Measured from that edge the VDP registers the request 10.9 +- 0.2
	// cycles later, so 29 cycles after 'time'. Only from there on do the 16
	// cycles of lookahead count. See:
	//    doc/internal/vdp-vram-timing/2026-measurement-analysis.md
	EmuTime request = time + VDPClock::duration(CPU_REQUEST_DELAY);

	if (cpuRequestIsTooEarly(request)) [[unlikely]] {
		if (!allowTooFastAccess) {
			// The VDP has nowhere to put this request: there is no VRAM
			// access for it, and the VRAM pointer does not advance. But
			// the VDP has a single data register, which every write to
			// the data port loads. So the write that is still waiting
			// for its slot now stores this byte instead of its own:
			// writing AAh and then 55h too quickly leaves one byte, 55h.
			// See doc/internal/vdp-vram-timing/cpu-write-pairs/README.md.
			tooFastCallback.execute();
			if (!isRead && pendingCpuAccess) {
				if (secondCpuSlot != EmuTime::infinity()) {
					if (!secondCpuVramReqIsRead) {
						secondCpuVramReqData = cpuVramData;
					}
				} else if (!cpuVramReqIsRead) {
					cpuVramReqData = cpuVramData;
				}
			}
			return;
		}
		// In 'ignore' mode no access may be lost, so free the buffer by
		// giving the access that is still waiting its turn now. (And don't
		// report it: this mode is selected precisely to not care.)
		flushCpuVramAccesses(time);
	}

	EmuTime slot = getAccessSlot(request, VDPAccessSlots::Delta::CPU_16);

	// The slot the request would have been granted if the CPU could use every
	// slot. When that is a 'tight' slot -- the continuation tick of a two-tick
	// CPU-slot waveform, which the CPU cannot be served in -- the VDP still
	// reserves it and spends it on a dummy read of 0x1FFFF, and serves the CPU
	// at the next slot. Only in a narrow window: taking the request cycles the
	// measurement repository reconstructs, 'request 18 to 21 cycles before
	// that slot' predicts 585 of the 603 dummy reads in the sprites-off
	// captures and 11 that did not happen. The boundary is not sharp -- 19
	// misses 154 of them, 17 invents 134 -- so this is the best integer rule
	// rather than an exact one.
	EmuTime dummy = getAccessSlot(request, VDPAccessSlots::Delta::CPU_16_ANY);
	if (dummy != slot) [[unlikely]] {
		auto margin = VDPClock(request).getTicksTill(dummy);
		if ((DUMMY_WINDOW_LO <= margin) && (margin < DUMMY_WINDOW_HI)) {
			syncCpuVramDummy.setSyncPoint(dummy);
		}
	}

	previousCpuSlot = slot;
	previousCpuSlotIsLate = VDPAccessSlots::isLateCpuSlot(
		getTicksThisFrame(slot) % TICKS_PER_LINE, *this);

	if (pendingCpuAccess) [[unlikely]] {
		// Accepted while the access before it has not happened yet: it gets
		// its sync point when that one fires. This is not rare: the VDP
		// registers the request 29 cycles after 'time', so a request that
		// finds the buffer free right after the previous access has its
		// port access up to 28 cycles before that access in emulated time.
		// The BIOS's OTIR/INIR scroll in TEXT2 does this every line: 138
		// cycles per byte, while a request there can wait 29 + 16 + 99
		// cycles for its slot. There can never be a third one, because
		// the CPU cannot issue two port accesses less than 66 cycles
		// apart while no slot table makes an accepted request wait more
		// than 100 + 18 cycles, so by the time a third one is accepted
		// the first access has taken place. The write data has to travel
		// with the request: the port access already put the new byte in
		// 'cpuVramData', while the access before it has yet to store its
		// own.
		assert(secondCpuSlot == EmuTime::infinity());
		assert(slot > *syncCpuVramAccess.isPending());
		secondCpuSlot = slot;
		secondCpuVramReqIsRead = isRead;
		secondCpuVramReqData = cpuVramData;
	} else {
		cpuVramReqIsRead = isRead;
		cpuVramReqData = cpuVramData;
		pendingCpuAccess = true;
		syncCpuVramAccess.setSyncPoint(slot);
	}
}

/** The V9938 has a single CPU VRAM request buffer, and it is not free again
  * until 'threshold' memory cycles before the access it was granted: +1 for a
  * plain slot, -1 for a late one. A request that arrives earlier than that is
  * lost. */
bool VDP::cpuRequestIsTooEarly(EmuTime request) const
{
	// Almost always the request arrives well after the slot granted to the
	// request before it, and is accepted whatever the padding in between
	// does: a line carries only 4 cycles of it. Only the marginal cases need
	// the exact distance, and those are always within a few cycles, so this
	// also keeps the tick counts below well inside 32 bits.
	if (request >= (previousCpuSlot + VDPClock::duration(5))) [[likely]] {
		return false;
	}
	int tick = getTicksThisFrame(request) % TICKS_PER_LINE;
	int threshold = previousCpuSlotIsLate ? -1 : 1;

	if (request >= previousCpuSlot) {
		// 0 to 4 cycles after it
		int n = narrow<int>(VDPClock(previousCpuSlot).getTicksTill(request));
		int distance = n ? (n - VDPAccessSlots::paddingCycles(
		                            (tick - n + TICKS_PER_LINE) % TICKS_PER_LINE,
		                            n, *this))
		                 : 0;
		return distance < threshold;
	} else {
		// Before it, which only a late slot can accept, and only by one
		// memory cycle. More than 5 cycles early is more than 2 memory
		// cycles early whatever the padding does.
		int n = narrow<int>(VDPClock(request).getTicksTill(previousCpuSlot));
		if (n > VDPAccessSlots::MAX_PADDING_SPAN) return true;
		int distance = -(n - VDPAccessSlots::paddingCycles(tick, n, *this));
		return distance < threshold;
	}
}

void VDP::execCpuVramDummy(EmuTime time)
{
	// The VDP grants this slot to the CPU but cannot serve the CPU in it, so
	// it spends the memory cycle on a read of 0x1FFFF. Nothing is latched and
	// the VRAM pointer does not move; the only thing that shows is that the
	// command engine does not get the slot either.
	cmdEngine->stealAccessSlot(time);
}

void VDP::flushCpuVramAccesses(EmuTime time)
{
	// Only in 'too_fast_vram_access == ignore' mode, where no access may be
	// lost: perform the accesses that have not had their slot yet.
	assert(allowTooFastAccess);
	while (pendingCpuAccess) {
		syncCpuVramAccess.removeSyncPoint();
		execCpuVramAccess(time);
	}
}

void VDP::executeCpuVramAccess(EmuTime time)
{
	// 'tmsOwedIncrements' is only non-zero on the Texas MSX1 VDPs: a read
	// that absorbed a second one is done one address further.
	int addr = (controlRegs[14] << 14) |
	           ((vramPointer + (cpuVramReqIsRead ? tmsOwedIncrements : 0)) & 0x3FFF);
	if (displayMode.isPlanar()) {
		// note: also extended VRAM is interleaved,
		//       because there is only 64kB it's interleaved
		//       with itself (every byte repeated twice)
		addr = ((addr << 16) | (addr >> 1)) & 0x1FFFF;
	}

	bool doAccess = [&] {
		if (!cpuExtendedVram) [[likely]] {
			return true;
		} else if (vram->getSize() == 192 * 1024) [[likely]] {
			addr = 0x20000 | (addr & 0xFFFF);
			return true;
		} else {
			return false;
		}
	}();
	if (doAccess) {
		if (cpuVramReqIsRead) {
			cpuVramData = vram->cpuRead(addr, time);
		} else {
			if (tmsEmptyAccess) [[unlikely]] {
				tmsEmptyAccess = false;
			} else {
				vram->cpuWrite(addr, cpuVramReqData, time);
			}
			if (isMSX1VDP()) {
				tmsLastWriteTime = time;
				tmsLastWriteAddr = addr;
			}
		}
	} else {
		if (cpuVramReqIsRead) {
			cpuVramData = 0xFF;
		} else {
			// nothing
		}
	}

	vramPointer = (vramPointer + 1 + tmsOwedIncrements) & 0x3FFF;
	tmsOwedIncrements = 0;
	if (vramPointer == 0 && displayMode.isV9938Mode()) {
		// In MSX2 video modes, pointer range is 128K.
		controlRegs[14] = (controlRegs[14] + 1) & 0x07;
	}
}

EmuTime VDP::getAccessSlot(EmuTime time, VDPAccessSlots::Delta delta) const
{
	return VDPAccessSlots::getAccessSlot(
		getFrameStartTime(), time, delta, *this);
}

VDPAccessSlots::Calculator VDP::getAccessSlotCalculator(
	EmuTime time, EmuTime limit) const
{
	return VDPAccessSlots::getCalculator(
		getFrameStartTime(), time, limit, *this);
}

uint8_t VDP::peekStatusReg(uint8_t reg, EmuTime time) const
{
	switch (reg) {
	case 0:
		spriteChecker->sync(time);
		return spriteChecker->peekStatusEarly(time);
	case 1:
		if (controlRegs[0] & 0x10) { // line int enabled
			return statusReg1 | (irqHorizontal.getState() ? 1:0);
		} else { // line int disabled
			// FH goes up at the start of the right border of IL and
			// goes down at the start of the next left border. That
			// is: in the text modes. In the other modes it goes up
			// FH_LEAD cycles before the right border (before HR),
			// and the window is FH_SHORTEN cycles shorter. Measured
			// on a V9958 by reading S#1 and S#2 at every Z80 cycle
			// of the line, see doc/internal/vdp-status-race/fh-window.md.
			// TODO: Precalc matchLength?
			static constexpr int FH_LEAD = 28;
			static constexpr int FH_SHORTEN = 5;
			bool text = displayMode.isTextMode();
			int afterMatch =
			       getTicksThisFrame(time) - horizontalScanOffset
			       + (text ? 0 : FH_LEAD);
			if (afterMatch < 0) {
				afterMatch += getTicksPerFrame();
				// afterMatch can still be negative at this
				// point, see scheduleHScan()
			}
			int matchLength = (text ? 87 : 59 - FH_SHORTEN)
			                  + 27 + 100 + 102;
			return statusReg1 |
			       (0 <= afterMatch && afterMatch < matchLength);
		}
	case 2: {
		// TODO: Once VDP keeps display/blanking state, keeping
		//       VR is probably part of that, so use it.
		//       --> Is isDisplayArea actually !VR?
		int ticksThisFrame = getTicksThisFrame(time);
		int displayEnd =
			displayStart + getNumberOfLines() * TICKS_PER_LINE;
		bool vr = ticksThisFrame < displayStart - TICKS_PER_LINE
		       || ticksThisFrame >= displayEnd;
		return statusReg2
			| (getHR(ticksThisFrame) ? 0x20 : 0x00)
			| (vr ? 0x40 : 0x00)
			| cmdEngine->peekStatus2(time);
	}
	case 3:
		return uint8_t(spriteChecker->getCollisionX(time));
	case 4:
		return uint8_t(spriteChecker->getCollisionX(time) >> 8) | 0xFE;
	case 5:
		return uint8_t(spriteChecker->getCollisionY(time));
	case 6:
		return uint8_t(spriteChecker->getCollisionY(time) >> 8) | 0xFC;
	case 7:
		return cmdEngine->readColor(time);
	case 8:
		return uint8_t(cmdEngine->getBorderX(time));
	case 9:
		return uint8_t(cmdEngine->getBorderX(time) >> 8) | 0xFE;
	default: // non-existent status register
		return 0xFF;
	}
}

uint8_t VDP::readStatusReg(uint8_t reg, EmuTime time)
{
	uint8_t ret = [&] {
		if (reg != 0) return peekStatusReg(reg, time);
		spriteChecker->sync(time);
		spriteChecker->checkStatusEarly(time);
		return statusReg0;
	}();
	switch (reg) {
	case 0:
		if ((time - fSetTime) < VDPClock::duration(getFLostWindow(*this).after)) {
			ret &= ~0x80; // F was set just before this read: it's lost
		}
		statusReg0ReadTime = time;
		spriteChecker->resetStatus();
		statusReg0 &= ~0x80;
		irqVertical.reset();
		break;
	case 1:
		if (controlRegs[0] & 0x10) { // line int enabled
			if ((time - fhSetTime) < VDPClock::duration(FH_LOST.after)) {
				ret &= ~0x01; // FH was set just before this read: it's lost
			}
			statusReg1ReadTime = time;
			irqHorizontal.reset();
		}
		break;
	case 5:
		spriteChecker->resetCollision();
		break;
	case 7:
		cmdEngine->resetColor();
		break;
	case 9:
		cmdEngine->resetBD();
		break;
	}
	return ret;
}

uint8_t VDP::readIO(uint16_t port, EmuTime time_)
{
	// See comment in writeIO().
	EmuTime time = time_;
	if (fixedVDPIOdelayCycles > 0) {
		time = cpu.waitCyclesZ80(time, fixedVDPIOdelayCycles);
	}

	assert(isInsideFrame(time));

	registerDataStored = false; // Abort any port #1 writes in progress.

	switch (port & (isMSX1VDP() ? 0x01 : 0x03)) {
	case 0: // VRAM data read
		return vramRead(time);
	case 1: // Status register read
		// Calculate status register contents.
		return readStatusReg(controlRegs[15], time);
	case 2:
	case 3:
		return 0xFF;
	default:
		UNREACHABLE;
	}
}

uint8_t VDP::peekIO(uint16_t /*port*/, EmuTime /*time*/) const
{
	// TODO not implemented
	return 0xFF;
}

void VDP::changeRegister(uint8_t reg, uint8_t val, EmuTime time)
{
	if (reg >= 32) {
		// MXC belongs to CPU interface;
		// other bits in this register belong to command engine.
		if (reg == 45) {
			cpuExtendedVram = (val & 0x40) != 0;
		}
		// Pass command register writes to command engine.
		if (reg < 47) {
			cmdEngine->setCmdReg(reg - 32, val, time);
		}
		return;
	}

	// Make sure only bits that actually exist are written.
	val &= controlValueMasks[reg];
	// Determine the difference between new and old value.
	uint8_t change = val ^ controlRegs[reg];

	// Register 13 is special because writing it resets blinking state,
	// even if the value in the register doesn't change.
	if (reg == 13) {
		// Switch to ON state unless ON period is zero.
		if (blinkState == ((val & 0xF0) == 0)) {
			renderer->updateBlinkState(!blinkState, time);
			blinkState = !blinkState;
		}

		if ((val & 0xF0) && (val & 0x0F)) {
			// Alternating colors, start with ON.
			blinkCount = (val >> 4) * 10;
		} else {
			// Stable color.
			blinkCount = 0;
		}
		// TODO when 'isFastBlinkEnabled()==true' the variables
		// 'blinkState' and 'blinkCount' represent the values at line 0.
		// This implementation is not correct for the partial remaining
		// frame after register 13 got changed.
	}

	if (!change) return;

	// Perform additional tasks before new value becomes active.
	switch (reg) {
	case 0:
		if (change & DisplayMode::REG0_MASK) {
			syncAtNextLine(syncSetMode, time);
		}
		break;
	case 1:
		if (change & 0x03) {
			// Update sprites on size and mag changes.
			spriteChecker->updateSpriteSizeMag(val, time);
		}
		// TODO: Reset vertical IRQ if IE0 is reset?
		if (change & DisplayMode::REG1_MASK) {
			syncAtNextLine(syncSetMode, time);
		}
		if (change & 0x40) {
			syncAtNextLine(syncSetBlank, time);
		}
		break;
	case 2: {
		unsigned base = (val << 10) | ~(~0u << 10);
		// TODO:
		// I reverted this fix.
		// Although the code is correct, there is also a counterpart in the
		// renderer that must be updated. I'm too tired now to find it.
		// Since name table checking is currently disabled anyway, keeping the
		// old code does not hurt.
		// Eventually this line should be re-enabled.
		/*
		if (displayMode.isPlanar()) {
			base = ((base << 16) | (base >> 1)) & 0x1FFFF;
		}
		*/
		renderer->updateNameBase(base, time);
		break;
	}
	case 7:
		if (getDisplayMode().getByte() != DisplayMode::GRAPHIC7) {
			if (change & 0xF0) {
				renderer->updateForegroundColor(val >> 4, time);
			}
			if (change & 0x0F) {
				renderer->updateBackgroundColor(val & 0x0F, time);
			}
		} else {
			renderer->updateBackgroundColor(val, time);
		}
		break;
	case 8:
		if (change & 0x20) {
			renderer->updateTransparency((val & 0x20) == 0, time);
			spriteChecker->updateTransparency((val & 0x20) == 0, time);
		}
		if (change & 0x02) {
			syncAtNextLine(syncSetSprites, time);
		}
		if (change & 0x08) {
			vram->updateVRMode((val & 0x08) != 0, time);
		}
		break;
	case 12:
		if (change & 0xF0) {
			renderer->updateBlinkForegroundColor(val >> 4, time);
		}
		if (change & 0x0F) {
			renderer->updateBlinkBackgroundColor(val & 0x0F, time);
		}
		break;
	case 16:
		// Any half-finished palette loads are aborted.
		paletteDataStored = false;
		break;
	case 18:
		if (change & 0x0F) {
			syncAtNextLine(syncHorAdjust, time);
		}
		break;
	case 23:
		spriteChecker->updateVerticalScroll(val, time);
		renderer->updateVerticalScroll(val, time);
		break;
	case 25:
		if (change & (DisplayMode::REG25_MASK | 0x40)) {
			updateDisplayMode(getDisplayMode().updateReg25(val),
			                  val & 0x40,
			                  time);
		}
		if (change & 0x08) {
			// YJK shifts the picture 4 pixels to the right. Unlike an
			// R#18 write, which waits for the next line, this takes
			// effect at the write itself, together with the YJK decode:
			// see doc/internal/vdp-status-race/yjk-timing.md.
			// Only the YJK part changes here: an R#18 write that is
			// still waiting for the next line is not taken early.
			int newHorAdjust = horizontalAdjust + ((val & 0x08) ? 4 : -4);
			renderer->updateHorizontalAdjust(newHorAdjust, time);
			horizontalAdjust = newHorAdjust;
		}
		if (change & 0x02) {
			renderer->updateBorderMask((val & 0x02) != 0, time);
		}
		if (change & 0x01) {
			renderer->updateMultiPage((val & 0x01) != 0, time);
		}
		break;
	case 26:
		renderer->updateHorizontalScrollHigh(val, time);
		break;
	case 27:
		renderer->updateHorizontalScrollLow(val, time);
		break;
	}

	// Commit the change.
	controlRegs[reg] = val;

	// Perform additional tasks after new value became active.
	// Because base masks cannot be read from the VDP, updating them after
	// the commit is equivalent to updating before.
	switch (reg) {
	case 0:
		if (change & 0x10) { // IE1
			if (val & 0x10) {
				scheduleHScan(time);
			} else {
				irqHorizontal.reset();
			}
		}
		break;
	case 1:
		if (change & 0x20) { // IE0
			if (val & 0x20) {
				// This behaviour is important. Without it,
				// the intro music in 'Andonis' is way too slow
				// and the intro logo of 'Zanac' is corrupted.
				if (statusReg0 & 0x80) {
					irqVertical.set();
				}
			} else {
				irqVertical.reset();
			}
		}
		if ((change & 0x80) && isVDPwithVRAMremapping()) {
			// confirmed: VRAM remapping only happens on TMS99xx
			// see VDPVRAM for details on the remapping itself
			vram->change4k8kMapping((val & 0x80) != 0);
		}
		break;
	case 2:
		updateNameBase(time);
		break;
	case 3:
	case 10:
		updateColorBase(time);
		if (vdpHasPatColMirroring()) updatePatternBase(time);
		break;
	case 4:
		updatePatternBase(time);
		break;
	case 5:
	case 11:
		updateSpriteAttributeBase(time);
		break;
	case 6:
		updateSpritePatternBase(time);
		break;
	case 9:
		if ((val & 1) && ! warningPrinted) {
			warningPrinted = true;
			dotClockDirectionCallback.execute();
			// TODO: Emulate such behaviour.
		}
		if (change & 0x02) {
			// An NT write gives this field the length of the rate NT
			// now selects. A write less than FIELD_END_LEAD cycles
			// before the field's end comes too late and leaves its
			// length as it is (the next field gets the new rate). When
			// the new rate's end is less than FIELD_END_LEAD cycles
			// ahead, or already past, the line counter runs on to its
			// wrap. The moment doesn't move with the horizontal adjust.
			// Measured with vdpnt, vdpnt2, vdpnt3 and vdpnt4 on a V9938
			// and two V9958s, see doc/internal/vdp-status-race.
			static constexpr int FIELD_END_LEAD = 400;
			int ticks = getTicksThisFrame(time) + FIELD_END_LEAD;
			if (ticks < linesPerFrame * TICKS_PER_LINE) {
				int lines = (val & 0x02) ? PAL_LINES : NTSC_LINES;
				if (lines * TICKS_PER_LINE <= ticks) {
					lines = NUM_LINES_MAX;
				}
				if (lines != linesPerFrame) {
					linesPerFrame = lines;
					syncVSync.removeSyncPoint();
					syncVSync.setSyncPoint(
						frameStartTime + getTicksPerFrame());
					scheduleHScan(time);
					scheduleVScan(time);
				}
			}
		}
		if (change & 0x80) {
			/*
			cerr << "changed to " << (val & 0x80 ? 212 : 192) << " lines"
				<< " at line " << (getTicksThisFrame(time) / TICKS_PER_LINE) << "\n";
			*/
			// The 192/212 lines bit is sampled at the display line
			// counter reset in the top border, which is where the
			// display start gets fixed (see execLineCountReset()), so
			// a change has no effect on the display start until then.
			// The display end, however, is a comparison against the
			// bit as it is now.
			scheduleVScan(time);
		}
		break;
	case 18:
		if (change & 0xF0) {
			// The display line counter reset moves with the vertical
			// adjust.
			scheduleLineCountReset(time);
		}
		break;
	case 19:
	case 23:
		scheduleHScan(time);
		break;
	case 25:
		if (change & 0x01) {
			updateNameBase(time);
		}
		break;
	}
}

void VDP::syncAtNextLine(SyncBase& type, EmuTime time) const
{
	// The processing of a new line starts in the middle of the left erase,
	// ~144 cycles after the sync signal. R#18 moves it, YJK doesn't. See
	// issue #1310.
	int offset = 144 + (getTimingAdjust() - 7) * 4;
	int line = (getTicksThisFrame(time) + TICKS_PER_LINE - offset) / TICKS_PER_LINE;
	int ticks = line * TICKS_PER_LINE + offset;
	EmuTime nextTime = frameStartTime + ticks;
	type.setSyncPoint(nextTime);
}

void VDP::updateNameBase(EmuTime time)
{
	unsigned base = (controlRegs[2] << 10) | ~(~0u << 10);
	// TODO:
	// I reverted this fix.
	// Although the code is correct, there is also a counterpart in the
	// renderer that must be updated. I'm too tired now to find it.
	// Since name table checking is currently disabled anyway, keeping the
	// old code does not hurt.
	// Eventually this line should be re-enabled.
	/*
	if (displayMode.isPlanar()) {
		base = ((base << 16) | (base >> 1)) & 0x1FFFF;
	}
	*/
	unsigned indexMask =
		  displayMode.isBitmapMode()
		? ~0u << 17 // TODO: Calculate actual value; how to handle planar?
		: ~0u << (displayMode.isTextMode() ? 12 : 10);
	if (controlRegs[25] & 0x01) {
		// Multi page scrolling. The same bit is used in character and
		// (non)planar-bitmap modes.
		// TODO test text modes
		indexMask &= ~0x8000;
	}
	vram->nameTable.setMask(base, indexMask, time);
}

void VDP::updateColorBase(EmuTime time)
{
	unsigned base = (controlRegs[10] << 14) | (controlRegs[3] << 6) | ~(~0u << 6);
	renderer->updateColorBase(base, time);
	switch (displayMode.getBase()) {
	case 0x09: // Text 2.
		// TODO: Enable this only if dual color is actually active.
		vram->colorTable.setMask(base, ~0u << 9, time);
		break;
	case 0x00: // Graphic 1.
		vram->colorTable.setMask(base, ~0u << 6, time);
		break;
	case 0x04: // Graphic 2.
		vram->colorTable.setMask(base | (vdpLacksMirroring() ? 0x1800 : 0), ~0u << 13, time);
		break;
	case 0x08: // Graphic 3.
		vram->colorTable.setMask(base, ~0u << 13, time);
		break;
	default:
		// Other display modes do not use a color table.
		vram->colorTable.disable(time);
	}
}

void VDP::updatePatternBase(EmuTime time)
{
	unsigned base = (controlRegs[4] << 11) | ~(~0u << 11);
	renderer->updatePatternBase(base, time);
	switch (displayMode.getBase()) {
	case 0x01: // Text 1.
	case 0x05: // Text 1 Q.
	case 0x09: // Text 2.
	case 0x00: // Graphic 1.
	case 0x02: // Multicolor.
	case 0x06: // Multicolor Q.
		vram->patternTable.setMask(base, ~0u << 11, time);
		break;
	case 0x04: // Graphic 2.
		if (vdpHasPatColMirroring()) {
			// TMS99XX has weird pattern table behavior: some
			// bits of the color-base register leak into the
			// pattern-base. See also:
			//   http://www.youtube.com/watch?v=XJljSJqzDR0
			base =  (controlRegs[4]         << 11)
			     | ((controlRegs[3] & 0x1f) <<  6)
			     | ~(~0u << 6);
		}
		vram->patternTable.setMask(base | (vdpLacksMirroring() ? 0x1800 : 0), ~0u << 13, time);
		break;
	case 0x08: // Graphic 3.
		vram->patternTable.setMask(base, ~0u << 13, time);
		break;
	default:
		// Other display modes do not use a pattern table.
		vram->patternTable.disable(time);
	}
}

void VDP::updateSpriteAttributeBase(EmuTime time)
{
	int mode = displayMode.getSpriteMode(isMSX1VDP());
	if (mode == 0) {
		vram->spriteAttribTable.disable(time);
		return;
	}
	unsigned baseMask = (controlRegs[11] << 15) | (controlRegs[5] << 7) | ~(~0u << 7);
	unsigned indexMask = mode == 1 ? ~0u << 7 : ~0u << 10;
	if (displayMode.isPlanar()) {
		baseMask = ((baseMask << 16) | (baseMask >> 1)) & 0x1FFFF;
		indexMask = ((indexMask << 16) | ~(1 << 16)) & (indexMask >> 1);
	}
	vram->spriteAttribTable.setMask(baseMask, indexMask, time);
}

void VDP::updateSpritePatternBase(EmuTime time)
{
	if (displayMode.getSpriteMode(isMSX1VDP()) == 0) {
		vram->spritePatternTable.disable(time);
		return;
	}
	unsigned baseMask = (controlRegs[6] << 11) | ~(~0u << 11);
	unsigned indexMask = ~0u << 11;
	if (displayMode.isPlanar()) {
		baseMask = ((baseMask << 16) | (baseMask >> 1)) & 0x1FFFF;
		indexMask = ((indexMask << 16) | ~(1 << 16)) & (indexMask >> 1);
	}
	vram->spritePatternTable.setMask(baseMask, indexMask, time);
}

void VDP::updateDisplayMode(DisplayMode newMode, bool cmdBit, EmuTime time)
{
	// Synchronize subsystems.
	vram->updateDisplayMode(newMode, cmdBit, time);

	// TODO: Is this a useful optimisation, or doesn't it help
	//       in practice?
	// What aspects have changed:
	// Switched from planar to non-planar or vice versa.
	bool planarChange =
		newMode.isPlanar() != displayMode.isPlanar();
	// Sprite mode changed.
	bool msx1 = isMSX1VDP();
	bool spriteModeChange =
		newMode.getSpriteMode(msx1) != displayMode.getSpriteMode(msx1);

	// Commit the new display mode.
	displayMode = newMode;

	// Speed up performance of bitmap/character mode splits:
	// leave last used character mode active.
	// TODO: Disable it if not used for some time.
	if (!displayMode.isBitmapMode()) {
		updateColorBase(time);
		updatePatternBase(time);
	}
	if (planarChange || spriteModeChange) {
		updateSpritePatternBase(time);
		updateSpriteAttributeBase(time);
	}
	updateNameBase(time);

	// To be extremely accurate, reschedule hscan when changing
	// from/to text mode. Text mode has different border width,
	// which affects the moment hscan occurs.
	// TODO: Why didn't I implement this yet?
	//       It's one line of code and overhead is not huge either.
}

void VDP::update(const Setting& setting) noexcept
{
	assert(&setting == one_of(&cmdTiming, &tooFastAccess));
	(void)setting;
	brokenCmdTiming    = cmdTiming    .getEnum();
	allowTooFastAccess = tooFastAccess.getEnum();

	if (allowTooFastAccess && pendingCpuAccess) [[unlikely]] {
		// Switched to 'ignore' while accesses were waiting for their slot.
		flushCpuVramAccesses(getCurrentTime());
	}
}

/*
 * Roughly measured RGB values in volts.
 * Voltages were in range of 1.12-5.04, and had 2 digits accuracy (it seems
 * minimum difference was 0.04 V).
 * Blue component of color 5 and red component of color 9 were higher than
 * the components for white... There are several methods to handle this...
 * 1) clip to values of white
 * 2) scale all colors by min/max of that component (means white is not 3x 255)
 * 3) scale per color if components for that color are beyond those of white
 * 4) assume the analog values are output by a DA converter, derive the digital
 *    values and scale that to the range 0-255 (thanks to FRS for this idea).
 *    This also results in white not being 3x 255, of course.
 *
 * Method 4 results in the table below and seems the most accurate (so far).
 *
 * Thanks to Tiago Valença and Carlos Mansur for measuring on a T7937A.
 */
static constexpr std::array<std::array<uint8_t, 3>, 16> TOSHIBA_PALETTE = {{
	{   0,   0,   0 },
	{   0,   0,   0 },
	{ 102, 204, 102 },
	{ 136, 238, 136 },
	{  68,  68, 221 },
	{ 119, 119, 255 },
	{ 187,  85,  85 },
	{ 119, 221, 221 },
	{ 221, 102, 102 },
	{ 255, 119, 119 },
	{ 204, 204,  85 },
	{ 238, 238, 136 },
	{  85, 170,  85 },
	{ 187,  85, 187 },
	{ 204, 204, 204 },
	{ 238, 238, 238 },
}};

/*
 * Palette for the YM2220 is a crude approximation based on the fact that the
 * pictures of a Yamaha AX-150 (YM2220) and a Philips NMS-8250 (V9938) have a
 * quite similar appearance. See first post here:
 *
 * https://www.msx.org/forum/msx-talk/hardware/unknown-vdp-yamaha-ym2220?page=3
 */
static constexpr std::array<std::array<uint8_t, 3>, 16> YM2220_PALETTE = {{
	{   0,   0,   0 },
	{   0,   0,   0 },
	{  36, 218,  36 },
	{ 200, 255, 109 },
	{  36,  36, 255 },
	{  72, 109, 255 },
	{ 182,  36,  36 },
	{  72, 218, 255 },
	{ 255,  36,  36 },
	{ 255, 175, 175 },
	{ 230, 230,   0 },
	{ 230, 230, 200 },
	{  36, 195,  36 },
	{ 218,  72, 182 },
	{ 182, 182, 182 },
	{ 255, 255, 255 },
}};

/*
How come the FM-X has a distinct palette while it clearly has a TMS9928 VDP?
Because it has an additional circuit that rework the palette for the same one
used in the Fujitsu FM-7. It's encoded in 3-bit RGB.

This seems to be the 24-bit RGB equivalent to the palette output by the FM-X on
its RGB connector:
*/
static constexpr std::array<std::array<uint8_t, 3>, 16> THREE_BIT_RGB_PALETTE = {{
	{   0,   0,   0 },
	{   0,   0,   0 },
	{   0, 255,   0 },
	{   0, 255,   0 },
	{   0,   0, 255 },
	{   0,   0, 255 },
	{ 255,   0,   0 },
	{   0, 255, 255 },
	{ 255,   0,   0 },
	{ 255,   0,   0 },
	{ 255, 255,   0 },
	{ 255, 255,   0 },
	{   0, 255,   0 },
	{ 255,   0, 255 },
	{ 255, 255, 255 },
	{ 255, 255, 255 },
}};

// Source: TMS9918/28/29 Data Book, page 2-17.

static constexpr std::array<std::array<float, 3>, 16> TMS9XXXA_ANALOG_OUTPUT = {
	//           Y     R-Y    B-Y    voltages
	std::array{0.00f, 0.47f, 0.47f},
	std::array{0.00f, 0.47f, 0.47f},
	std::array{0.53f, 0.07f, 0.20f},
	std::array{0.67f, 0.17f, 0.27f},
	std::array{0.40f, 0.40f, 1.00f},
	std::array{0.53f, 0.43f, 0.93f},
	std::array{0.47f, 0.83f, 0.30f},
	std::array{0.73f, 0.00f, 0.70f},
	std::array{0.53f, 0.93f, 0.27f},
	std::array{0.67f, 0.93f, 0.27f},
	std::array{0.73f, 0.57f, 0.07f},
	std::array{0.80f, 0.57f, 0.17f},
	std::array{0.47f, 0.13f, 0.23f},
	std::array{0.53f, 0.73f, 0.67f},
	std::array{0.80f, 0.47f, 0.47f},
	std::array{1.00f, 0.47f, 0.47f},
};

std::array<std::array<uint8_t, 3>, 16> VDP::getMSX1Palette() const
{
	assert(isMSX1VDP());
	if (MSXDevice::getDeviceConfig().findChild("rgboutput3bit") != nullptr) {
		return THREE_BIT_RGB_PALETTE;
	}
	if ((version & VM_TOSHIBA_PALETTE) != 0) {
		return TOSHIBA_PALETTE;
	}
	if ((version & VM_YM2220_PALETTE) != 0) {
		return YM2220_PALETTE;
	}
	std::array<std::array<uint8_t, 3>, 16> tmsPalette;
	for (auto color : xrange(16)) {
		// convert from analog output to YPbPr
		float Y  = TMS9XXXA_ANALOG_OUTPUT[color][0];
		float Pr = TMS9XXXA_ANALOG_OUTPUT[color][1] - 0.5f;
		float Pb = TMS9XXXA_ANALOG_OUTPUT[color][2] - 0.5f;
		// apply the saturation
		Pr *= (narrow<float>(saturationPr) * (1.0f / 100.0f));
		Pb *= (narrow<float>(saturationPb) * (1.0f / 100.0f));
		// convert to RGB as follows:
		/*
		  |R|   | 1  0      1.402 |   |Y |
		  |G| = | 1 -0.344 -0.714 | x |Pb|
		  |B|   | 1  1.722  0     |   |Pr|
		*/
		float R = Y +           0 + 1.402f * Pr;
		float G = Y - 0.344f * Pb - 0.714f * Pr;
		float B = Y + 1.722f * Pb +           0;
		// blow up with factor of 255
		R *= 255;
		G *= 255;
		B *= 255;
		// the final result is that these values
		// are clipped in the [0:255] range.
		// Note: Using roundf instead of std::round because libstdc++ when
		//       built on top of uClibc lacks std::round; uClibc does provide
		//       roundf, but lacks other C99 math functions and that makes
		//       libstdc++ disable all wrappers for C99 math functions.
		tmsPalette[color][0] = Math::clipIntToByte(narrow_cast<int>(roundf(R)));
		tmsPalette[color][1] = Math::clipIntToByte(narrow_cast<int>(roundf(G)));
		tmsPalette[color][2] = Math::clipIntToByte(narrow_cast<int>(roundf(B)));
		// std::cerr << color << " " << int(tmsPalette[color][0]) << " " << int(tmsPalette[color][1]) <<" " << int(tmsPalette[color][2]) << '\n';
	}
	return tmsPalette;
}

const RawFrame* VDP::getWorkingFrame(EmuTime time)
{
	return renderer->getWorkingFrame(time);
}

const RawFrame* VDP::getLastFrame() const
{
	return renderer->getLastFrame();
}

// RegDebug

VDP::RegDebug::RegDebug(const VDP& vdp_)
	: SimpleDebuggable(vdp_.getMotherBoard(),
	                   vdp_.getName() + " regs", "VDP registers.", 0x40)
{
}

uint8_t VDP::RegDebug::read(unsigned address, EmuTime time)
{
	const auto& vdp = OUTER(VDP, vdpRegDebug);
	return vdp.peekRegister(address, time);
}

void VDP::RegDebug::write(unsigned address, uint8_t value, EmuTime time)
{
	auto& vdp = OUTER(VDP, vdpRegDebug);
	// Ignore writes to registers >= 8 on MSX1. An alternative is to only
	// expose 8 registers. But changing that now breaks backwards
	// compatibility with some existing scripts. E.g. script that queries
	// PAL vs NTSC in a VDP agnostic way.
	if ((address >= 8) && vdp.isMSX1VDP()) return;
	vdp.changeRegister(narrow<uint8_t>(address), value, time);
}


// StatusRegDebug

VDP::StatusRegDebug::StatusRegDebug(const VDP& vdp_)
	: SimpleDebuggable(vdp_.getMotherBoard(),
	                   vdp_.getName() + " status regs", "VDP status registers.", 0x10)
{
}

uint8_t VDP::StatusRegDebug::read(unsigned address, EmuTime time)
{
	const auto& vdp = OUTER(VDP, vdpStatusRegDebug);
	return vdp.peekStatusReg(narrow<uint8_t>(address), time);
}


// PaletteDebug

VDP::PaletteDebug::PaletteDebug(const VDP& vdp_)
	: SimpleDebuggable(vdp_.getMotherBoard(),
	                   vdp_.getName() + " palette", "V99x8 palette (RBG format)", 0x20)
{
}

uint8_t VDP::PaletteDebug::read(unsigned address)
{
	const auto& vdp = OUTER(VDP, vdpPaletteDebug);
	uint16_t grb = vdp.getPalette(address / 2);
	return (address & 1) ? narrow_cast<uint8_t>(grb >> 8)
	                     : narrow_cast<uint8_t>(grb & 0xff);
}

void VDP::PaletteDebug::write(unsigned address, uint8_t value, EmuTime time)
{
	auto& vdp = OUTER(VDP, vdpPaletteDebug);
	// Ignore writes on MSX1. An alternative could be to not expose the
	// palette at all, but allowing read-only access could be useful for
	// some scripts.
	if (vdp.isMSX1VDP()) return;

	unsigned index = address / 2;
	uint16_t grb = vdp.getPalette(index);
	grb = (address & 1)
	    ? uint16_t((grb & 0x0077) | ((value & 0x07) << 8))
	    : uint16_t((grb & 0x0700) | ((value & 0x77) << 0));
	vdp.setPalette(index, grb, time);
}


// class VRAMPointerDebug

VDP::VRAMPointerDebug::VRAMPointerDebug(const VDP& vdp_)
	: SimpleDebuggable(vdp_.getMotherBoard(), vdp_.getName() == "VDP" ?
			"VRAM pointer" : vdp_.getName() + " VRAM pointer",
			"VDP VRAM pointer (14 lower bits)", 2)
{
}

uint8_t VDP::VRAMPointerDebug::read(unsigned address)
{
	const auto& vdp = OUTER(VDP, vramPointerDebug);
	if (address & 1) {
		return narrow_cast<uint8_t>(vdp.vramPointer >> 8);  // TODO add read/write mode?
	} else {
		return narrow_cast<uint8_t>(vdp.vramPointer & 0xFF);
	}
}

void VDP::VRAMPointerDebug::write(unsigned address, uint8_t value, EmuTime /*time*/)
{
	auto& vdp = OUTER(VDP, vramPointerDebug);
	int& ptr = vdp.vramPointer;
	if (address & 1) {
		ptr = (ptr & 0x00FF) | ((value & 0x3F) << 8);
	} else {
		ptr = (ptr & 0xFF00) | value;
	}
}

// class RegisterLatchStatusDebug

VDP::RegisterLatchStatusDebug::RegisterLatchStatusDebug(const VDP &vdp_)
	: SimpleDebuggable(vdp_.getMotherBoard(),
			vdp_.getName() + " register latch status", "V99x8 register latch status (0 = expecting a value, 1 = expecting a register)", 1)
{
}

uint8_t VDP::RegisterLatchStatusDebug::read(unsigned /*address*/)
{
	const auto& vdp = OUTER(VDP, registerLatchStatusDebug);
	return uint8_t(vdp.registerDataStored);
}

// class VramAccessStatusDebug

VDP::VramAccessStatusDebug::VramAccessStatusDebug(const VDP &vdp_)
	: SimpleDebuggable(vdp_.getMotherBoard(), vdp_.getName() == "VDP" ?
			"VRAM access status" : vdp_.getName() + " VRAM access status",
			"VDP VRAM access status (0 = ready to read, 1 = ready to write)", 1)
{
}

uint8_t VDP::VramAccessStatusDebug::read(unsigned /*address*/)
{
	const auto& vdp = OUTER(VDP, vramAccessStatusDebug);
	return uint8_t(vdp.writeAccess);
}

// class PaletteLatchStatusDebug

VDP::PaletteLatchStatusDebug::PaletteLatchStatusDebug(const VDP &vdp_)
	: SimpleDebuggable(vdp_.getMotherBoard(),
			vdp_.getName() + " palette latch status", "V99x8 palette latch status (0 = expecting red & blue, 1 = expecting green)", 1)
{
}

uint8_t VDP::PaletteLatchStatusDebug::read(unsigned /*address*/)
{
	const auto& vdp = OUTER(VDP, paletteLatchStatusDebug);
	return uint8_t(vdp.paletteDataStored);
}

// class DataLatchDebug

VDP::DataLatchDebug::DataLatchDebug(const VDP &vdp_)
	: SimpleDebuggable(vdp_.getMotherBoard(),
			vdp_.getName() + " data latch value", "V99x8 data latch value (byte)", 1)
{
}

uint8_t VDP::DataLatchDebug::read(unsigned /*address*/)
{
	const auto& vdp = OUTER(VDP, dataLatchDebug);
	return vdp.dataLatch;
}

// class Info

VDP::Info::Info(VDP& vdp_, const std::string& name_, std::string helpText_)
	: InfoTopic(vdp_.getMotherBoard().getMachineInfoCommand(),
		    strCat(vdp_.getName(), '_', name_))
	, vdp(vdp_)
	, helpText(std::move(helpText_))
{
}

void VDP::Info::execute(std::span<const TclObject> /*tokens*/, TclObject& result) const
{
	result = calc(vdp.getCurrentTime());
}

std::string VDP::Info::help(std::span<const TclObject> /*tokens*/) const
{
	return helpText;
}


// class FrameCountInfo

VDP::FrameCountInfo::FrameCountInfo(VDP& vdp_)
	: Info(vdp_, "frame_count",
	       "The current frame number, starts counting at 0 "
	       "when MSX is powered up or reset.")
{
}

int VDP::FrameCountInfo::calc(EmuTime /*time*/) const
{
	return vdp.frameCount;
}


// class CycleInFrameInfo

VDP::CycleInFrameInfo::CycleInFrameInfo(VDP& vdp_)
	: Info(vdp_, "cycle_in_frame",
	       "The number of VDP cycles since the beginning of "
	       "the current frame. The VDP runs at 6 times the Z80 "
	       "clock frequency, so at approximately 21.5MHz.")
{
}

int VDP::CycleInFrameInfo::calc(EmuTime time) const
{
	return vdp.getTicksThisFrame(time);
}


// class LineInFrameInfo

VDP::LineInFrameInfo::LineInFrameInfo(VDP& vdp_)
	: Info(vdp_, "line_in_frame",
	       "The absolute line number since the beginning of "
	       "the current frame. Goes from 0 till 262 (NTSC) or "
	       "313 (PAL). Note that this number includes the "
	       "border lines, use 'msx_y_pos' to get MSX "
	       "coordinates.")
{
}

int VDP::LineInFrameInfo::calc(EmuTime time) const
{
	return vdp.getTicksThisFrame(time) / VDP::TICKS_PER_LINE;
}


// class CycleInLineInfo

VDP::CycleInLineInfo::CycleInLineInfo(VDP& vdp_)
	: Info(vdp_, "cycle_in_line",
	       "The number of VDP cycles since the beginning of "
	       "the current line. See also 'cycle_in_frame'."
	       "Note that this includes the cycles in the border, "
	       "use 'msx_x256_pos' or 'msx_x512_pos' to get MSX "
	       "coordinates.")
{
}

int VDP::CycleInLineInfo::calc(EmuTime time) const
{
	return vdp.getTicksThisFrame(time) % VDP::TICKS_PER_LINE;
}


// class MsxYPosInfo

VDP::MsxYPosInfo::MsxYPosInfo(VDP& vdp_)
	: Info(vdp_, "msx_y_pos",
	       "Similar to 'line_in_frame', but expressed in MSX "
	       "coordinates. So lines in the top border have "
	       "negative coordinates, lines in the bottom border "
	       "have coordinates bigger or equal to 192 or 212.")
{
}

int VDP::MsxYPosInfo::calc(EmuTime time) const
{
	return vdp.getMSXPos(time).y;
}


// class MsxX256PosInfo

VDP::MsxX256PosInfo::MsxX256PosInfo(VDP& vdp_)
	: Info(vdp_, "msx_x256_pos",
	       "Similar to 'cycle_in_frame', but expressed in MSX "
	       "coordinates. So a position in the left border has "
	       "a negative coordinate and a position in the right "
	       "border has a coordinate bigger or equal to 256. "
	       "See also 'msx_x512_pos'.")
{
}

int VDP::MsxX256PosInfo::calc(EmuTime time) const
{
	return vdp.getMSXPos(time).x / 2;
}


// class MsxX512PosInfo

VDP::MsxX512PosInfo::MsxX512PosInfo(VDP& vdp_)
	: Info(vdp_, "msx_x512_pos",
	       "Similar to 'cycle_in_frame', but expressed in "
	       "'narrow' (screen 7) MSX coordinates. So a position "
	       "in the left border has a negative coordinate and "
	       "a position in the right border has a coordinate "
	       "bigger or equal to 512. See also 'msx_x256_pos'.")
{
}

int VDP::MsxX512PosInfo::calc(EmuTime time) const
{
	return vdp.getMSXPos(time).x;
}


// version 1: initial version
// version 2: added frameCount
// version 3: removed verticalAdjust
// version 4: removed lineZero
// version 5: replace readAhead->cpuVramData, added cpuVramReqIsRead
// version 6: added cpuVramReqAddr to solve too_fast_vram_access issue
// version 7: removed cpuVramReqAddr again, fixed issue in a different way
// version 8: removed 'userData' from Schedulable
// version 9: update sprite-enabled-status only once per line
// version 10: added writeAccess
// version 11: added previousCpuSlot, previousCpuSlotIsLate, secondCpuSlot, secondCpuVramReqIsRead
// version 12: added isSlotTableDisplayArea and its two sync points
// version 13: added cpuVramReqData, secondCpuVramReqData
// version 14: added syncLineCountReset and lineCountResetSyncTime; displayStart
//             is latched there instead of at frame start
// version 15: added statusReg0ReadTime, fSetTime, statusReg1ReadTime, fhSetTime
// version 16: replaced palTiming by linesPerFrame
// version 17: added tmsOwedIncrements, tmsLastWriteTime, tmsLastWriteAddr,
//             tmsEmptyAccess, tmsPendingSlot
template<typename Archive>
void VDP::serialize(Archive& ar, unsigned serVersion)
{
	ar.template serializeBase<MSXDevice>(*this);

	if (ar.versionAtLeast(serVersion, 8)) {
		ar.serialize("syncVSync",         syncVSync,
		             "syncDisplayStart",  syncDisplayStart,
		             "syncVScan",         syncVScan,
		             "syncHScan",         syncHScan,
		             "syncHorAdjust",     syncHorAdjust,
		             "syncSetMode",       syncSetMode,
		             "syncSetBlank",      syncSetBlank,
		             "syncCpuVramAccess", syncCpuVramAccess);
		             // no need for syncCmdDone (only used for probe)
		if (ar.versionAtLeast(serVersion, 11)) {
			ar.serialize("syncCpuVramDummy", syncCpuVramDummy);
		}
		if (ar.versionAtLeast(serVersion, 12)) {
			ar.serialize("syncSlotTableStart", syncSlotTableStart,
			             "syncSlotTableEnd",   syncSlotTableEnd);
		}
		if (ar.versionAtLeast(serVersion, 14)) {
			ar.serialize("syncLineCountReset", syncLineCountReset);
		}
	} else {
		Schedulable::restoreOld(ar,
			{&syncVSync, &syncDisplayStart, &syncVScan,
			 &syncHScan, &syncHorAdjust, &syncSetMode,
			 &syncSetBlank, &syncCpuVramAccess});
	}

	// not serialized
	//    std::unique_ptr<Renderer> renderer;
	//    VdpVersion version;
	//    int controlRegMask;
	//    uint8_t controlValueMasks[32];
	//    bool warningPrinted;

	ar.serialize("irqVertical",          irqVertical,
	             "irqHorizontal",        irqHorizontal,
	             "frameStartTime",       frameStartTime,
	             "displayStartSyncTime", displayStartSyncTime,
	             "vScanSyncTime",        vScanSyncTime,
	             "hScanSyncTime",        hScanSyncTime,
	             "displayStart",         displayStart,
	             "horizontalScanOffset", horizontalScanOffset,
	             "horizontalAdjust",     horizontalAdjust,
	             "registers",            controlRegs,
	             "blinkCount",           blinkCount,
	             "vramPointer",          vramPointer,
	             "palette",              palette,
	             "isDisplayArea",        isDisplayArea);
	bool palTiming = true; // only in older states
	if (!ar.versionAtLeast(serVersion, 16)) {
		ar.serialize("palTiming", palTiming);
	}
	ar.serialize("interlaced",           interlaced,
	             "statusReg0",           statusReg0,
	             "statusReg1",           statusReg1,
	             "statusReg2",           statusReg2,
	             "blinkState",           blinkState,
	             "dataLatch",            dataLatch,
	             "registerDataStored",   registerDataStored,
	             "paletteDataStored",    paletteDataStored);
	if (ar.versionAtLeast(serVersion, 5)) {
		ar.serialize("cpuVramData",      cpuVramData,
		             "cpuVramReqIsRead", cpuVramReqIsRead);
	} else {
		ar.serialize("readAhead", cpuVramData);
	}
	ar.serialize("cpuExtendedVram", cpuExtendedVram,
	             "displayEnabled",  displayEnabled);
	uint8_t mode = displayMode.getByte();
	ar.serialize("displayMode", mode);
	displayMode.setByte(mode);

	ar.serialize("cmdEngine",     *cmdEngine,
	             "spriteChecker", *spriteChecker, // must come after displayMode
	             "vram",          *vram); // must come after controlRegs and after spriteChecker
	if constexpr (Archive::IS_LOADER) {
		pendingCpuAccess = syncCpuVramAccess.isPending().has_value();
		update(tooFastAccess);
	}
	if (ar.versionAtLeast(serVersion, 16)) {
		ar.serialize("linesPerFrame", linesPerFrame);
	} else if constexpr (Archive::IS_LOADER) {
		linesPerFrame = palTiming ? PAL_LINES : NTSC_LINES;
	}

	if (ar.versionAtLeast(serVersion, 2)) {
		ar.serialize("frameCount", frameCount);
	} else {
		assert(Archive::IS_LOADER);
		// We could estimate the frameCount (assume framerate was
		// constant the whole time). But I think it's better to have
		// an obviously wrong value than an almost correct value.
		frameCount = 0;
	}

	if (ar.versionAtLeast(serVersion, 9)) {
		ar.serialize("syncSetSprites", syncSetSprites);
		ar.serialize("spriteEnabled", spriteEnabled);
	} else {
		assert(Archive::IS_LOADER);
		spriteEnabled = (controlRegs[8] & 0x02) == 0;
	}
	if (ar.versionAtLeast(serVersion, 10)) {
		ar.serialize("writeAccess", writeAccess);
	} else {
		writeAccess = !cpuVramReqIsRead; // best guess
	}

	if (ar.versionAtLeast(serVersion, 12)) {
		ar.serialize("isSlotTableDisplayArea", isSlotTableDisplayArea);
	} else if constexpr (Archive::IS_LOADER) {
		// Close enough: it differs from 'isDisplayArea' for one line a frame.
		isSlotTableDisplayArea = isDisplayArea;
	}

	if (ar.versionAtLeast(serVersion, 14)) {
		ar.serialize("lineCountResetSyncTime", lineCountResetSyncTime);
	} else if constexpr (Archive::IS_LOADER) {
		// Older states computed displayStart at frame start. That is
		// the value the reset would latch too, so if this frame's reset
		// is still ahead just schedule it; it then only re-schedules
		// what was already pending.
		lineCountResetSyncTime = frameStartTime.getTime();
		scheduleLineCountReset(getCurrentTime());
	}

	if (ar.versionAtLeast(serVersion, 15)) {
		ar.serialize("statusReg0ReadTime", statusReg0ReadTime,
		             "fSetTime",           fSetTime,
		             "statusReg1ReadTime", statusReg1ReadTime,
		             "fhSetTime",          fhSetTime);
	}

	if (ar.versionAtLeast(serVersion, 17)) {
		ar.serialize("tmsOwedIncrements", tmsOwedIncrements,
		             "tmsLastWriteTime",  tmsLastWriteTime,
		             "tmsLastWriteAddr",  tmsLastWriteAddr,
		             "tmsEmptyAccess",    tmsEmptyAccess,
		             "tmsPendingSlot",    tmsPendingSlot);
	}

	if (ar.versionAtLeast(serVersion, 11)) {
		ar.serialize("previousCpuSlot",        previousCpuSlot,
		             "previousCpuSlotIsLate",  previousCpuSlotIsLate,
		             "secondCpuSlot",          secondCpuSlot,
		             "secondCpuVramReqIsRead", secondCpuVramReqIsRead);
	} else if constexpr (Archive::IS_LOADER) {
		// The first CPU-VRAM request after loading is then always
		// accepted, which is at most one request too many.
		previousCpuSlot = EmuTime::zero();
		previousCpuSlotIsLate = false;
		secondCpuSlot = EmuTime::infinity();
	}
	if (ar.versionAtLeast(serVersion, 13)) {
		ar.serialize("cpuVramReqData",       cpuVramReqData,
		             "secondCpuVramReqData", secondCpuVramReqData);
	} else if constexpr (Archive::IS_LOADER) {
		// Right unless a second write was accepted just before saving.
		cpuVramReqData = cpuVramData;
		secondCpuVramReqData = cpuVramData;
	}

	// externalVideo does not need serializing. It is set on load by the
	// external video source (e.g. PioneerLDControl).
	//
	// TODO should superimposing be serialized? It cannot be recalculated
	// from register values (it depends on the register values at the start
	// of this frame). But it will be correct at the start of the next
	// frame. Probably good enough.

	if constexpr (Archive::IS_LOADER) {
		renderer->reInit();
	}
}
INSTANTIATE_SERIALIZE_METHODS(VDP);
REGISTER_MSXDEVICE(VDP, "VDP");

} // namespace openmsx
