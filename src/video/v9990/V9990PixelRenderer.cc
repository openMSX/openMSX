#include "V9990PixelRenderer.hh"

#include "V9990.hh"
#include "V9990DisplayTiming.hh"
#include "V9990Rasterizer.hh"
#include "V9990VRAM.hh"

#include "Display.hh"
#include "PostProcessor.hh"
#include "RenderSettings.hh"
#include "VideoSystem.hh"

#include "BooleanSetting.hh"
#include "Event.hh"
#include "EventDistributor.hh"
#include "IntegerSetting.hh"
#include "MSXMotherBoard.hh"
#include "Reactor.hh"
#include "RealTime.hh"
#include "Timer.hh"
#include "VideoSourceSetting.hh"

#include "narrow.hh"
#include "one_of.hh"
#include "unreachable.hh"

#include <algorithm>
#include <cassert>
#include <utility>

namespace openmsx {

// "Palette snow": measured on a real V9990 (see doc/internal/v9990-palsnow/),
// every byte read from or written to the palette data port while the picture
// or the border is being drawn puts a stray dot on the screen at the position
// of the beam. The dot has the color of the accessed palette entry. Only
// pixels that get their color from the palette are affected.
//
// This is modeled as: the palette RAM has only a single access port, and the
// CPU gets priority. So while the CPU accesses the palette, every palette
// lookup made by the video output returns the entry accessed by the CPU.
//
// The duration is chosen so that we get 1 pixel wide dots in B1 mode. The
// measured dots are 1 to 2 pixels wide in that mode (only B1 was measured).
// Because it's a duration, the dots are wider (when counted in pixels) in the
// modes with a higher horizontal resolution. That's not verified.
static constexpr int SNOW_DURATION = 8; // in UC ticks

V9990PixelRenderer::V9990PixelRenderer(V9990& vdp_)
	: vdp(vdp_)
	, eventDistributor(vdp.getReactor().getEventDistributor())
	, realTime(vdp.getMotherBoard().getRealTime())
	, renderSettings(vdp.getReactor().getDisplay().getRenderSettings())
	, videoSourceSetting(vdp.getMotherBoard().getVideoSource())
	, rasterizer(vdp.getReactor().getDisplay().
	                getVideoSystem().createV9990Rasterizer(vdp))
	, paletteSnowSetting(vdp.getMotherBoard().getSharedStuff<BooleanSetting>(
		"v9990_palette_snow",
		vdp.getCommandController(), "v9990_palette_snow",
		"Show the stray dots ('snow') that a real V9990 shows when its "
		"palette is read or written while the screen is being drawn "
		"(only shown when the 'accuracy' setting is 'pixel')", true))
{
	reset(vdp.getMotherBoard().getCurrentTime());

	renderSettings.getMaxFrameSkipSetting().attach(*this);
	renderSettings.getMinFrameSkipSetting().attach(*this);
}

V9990PixelRenderer::~V9990PixelRenderer()
{
	renderSettings.getMaxFrameSkipSetting().detach(*this);
	renderSettings.getMinFrameSkipSetting().detach(*this);
}

PostProcessor* V9990PixelRenderer::getPostProcessor() const
{
	return rasterizer->getPostProcessor();
}

void V9990PixelRenderer::reset(EmuTime time)
{
	displayEnabled = vdp.isDisplayEnabled();
	setDisplayMode(vdp.getDisplayMode(), time);
	setColorMode(vdp.getColorMode(), time);

	snowEndX = snowEndY = 0;
	rasterizer->reset();
}

void V9990PixelRenderer::frameStart(EmuTime time)
{
	if (!rasterizer->isActive()) {
		frameSkipCounter = 999;
		drawFrame = false;
		prevDrawFrame = false;
		return;
	}
	prevDrawFrame = drawFrame;
	if (vdp.isInterlaced() && renderSettings.getDeinterlace() &&
	    vdp.getEvenOdd() && vdp.isEvenOddEnabled()) {
		// deinterlaced odd frame, do same as even frame
	} else {
		if (frameSkipCounter < renderSettings.getMinFrameSkip()) {
			++frameSkipCounter;
			drawFrame = false;
		} else if (frameSkipCounter >= renderSettings.getMaxFrameSkip()) {
			frameSkipCounter = 0;
			drawFrame = true;
		} else {
			++frameSkipCounter;
			if (rasterizer->isRecording()) {
				drawFrame = true;
			} else {
				drawFrame = realTime.timeLeft(
					unsigned(finishFrameDuration), time);
			}
			if (drawFrame) {
				frameSkipCounter = 0;
			}
		}
	}
	if (!drawFrame) return;

	accuracy = renderSettings.getAccuracy();
	lastX = 0;
	lastY = 0;
	snowEndX = snowEndY = 0;
	verticalOffsetA = verticalOffsetB = vdp.getTopBorder();

	// Make sure that the correct timing is used
	setDisplayMode(vdp.getDisplayMode(), time);
	rasterizer->frameStart();
}

void V9990PixelRenderer::frameEnd(EmuTime time)
{
	bool skipEvent = !drawFrame;
	if (drawFrame) {
		// Render last changes in this frame before starting a new frame
		sync(time, true);

		auto time1 = Timer::getTime();
		rasterizer->frameEnd(time);
		auto time2 = Timer::getTime();
		auto current = narrow_cast<float>(time2 - time1);
		const float ALPHA = 0.2f;
		finishFrameDuration = finishFrameDuration * (1 - ALPHA) +
		                      current * ALPHA;

		if (vdp.isInterlaced() && vdp.isEvenOddEnabled() &&
		    renderSettings.getDeinterlace() &&
		    !prevDrawFrame) {
			// dont send event in deinterlace mode when
			// previous frame was not rendered
			skipEvent = true;
		}

	}
	if (vdp.getMotherBoard().isActive() &&
	    !vdp.getMotherBoard().isFastForwarding()) {
		eventDistributor.distributeEvent(FinishFrameEvent(
			rasterizer->getPostProcessor()->getVideoSource(),
			videoSourceSetting.getSource(),
			skipEvent));
	}
}

void V9990PixelRenderer::sync(EmuTime time, bool force)
{
	if (!drawFrame) return;

	if (accuracy != RenderSettings::Accuracy::SCREEN || force) {
		vdp.getVRAM().sync(time);
		renderUntil(time);
	}
}

void V9990PixelRenderer::renderUntil(EmuTime time)
{
	// Translate time to pixel position
	int limitTicks = vdp.getUCTicksThisFrame(time);
	assert(limitTicks <=
	       V9990DisplayTiming::getUCTicksPerFrame(vdp.isPalTiming()));
	auto [toX, toY] = [&] {
		switch (accuracy) {
		case RenderSettings::Accuracy::PIXEL:
			return std::pair{
				limitTicks % V9990DisplayTiming::UC_TICKS_PER_LINE,
				limitTicks / V9990DisplayTiming::UC_TICKS_PER_LINE
			};
		case RenderSettings::Accuracy::LINE:
		case RenderSettings::Accuracy::SCREEN:
			// TODO figure out rounding point
			return std::pair{
				0,
				(limitTicks + V9990DisplayTiming::UC_TICKS_PER_LINE - 400) /
				     V9990DisplayTiming::UC_TICKS_PER_LINE
			};
		default:
			UNREACHABLE;
		}
	}();
	if (std::pair(snowEndY, snowEndX) > std::pair(lastY, lastX)) {
		// First draw (the remaining part of) the palette snow.
		auto [y, x] = std::min(std::pair(toY, toX), std::pair(snowEndY, snowEndX));
		// Using the current color of this entry is fine: the palette
		// only changes after a sync (so after this snow is drawn).
		rasterizer->setPaletteSnow(snowIndex);
		renderTo(x, y);
		rasterizer->setPaletteSnow({});
	}
	renderTo(toX, toY);
}

void V9990PixelRenderer::renderTo(int toX, int toY)
{
	if ((toX == lastX) && (toY == lastY)) return;

	// edges of the DISPLAY part of the vdp output
	int left       = vdp.getLeftBorder();
	int right      = vdp.getRightBorder();
	int rightEdge  = V9990DisplayTiming::UC_TICKS_PER_LINE;

	if (displayEnabled) {
		// Left border
		subdivide(lastX, lastY, toX, toY, 0, left, DRAW_BORDER);
		// Display area
		//  It's possible this draws a few pixels too many (this
		//  allowed to simplify the implementation of the Bx modes).
		//  So it's important to draw from left to right (right border
		//  must come _after_ display area).
		subdivide(lastX, lastY, toX, toY, left, right, DRAW_DISPLAY);
		// Right border
		subdivide(lastX, lastY, toX, toY, right, rightEdge, DRAW_BORDER);
	} else {
		// complete screen
		subdivide(lastX, lastY, toX, toY, 0, rightEdge, DRAW_BORDER);
	}

	lastX = toX;
	lastY = toY;
}

void V9990PixelRenderer::updateVRAM(EmuTime time)
{
	// Called just before a VRAM byte changes. Draw the lines the beam has
	// already passed, so they use the old VRAM contents. Like
	// PixelRenderer::updateVRAM() for the V99x8, this only rasterizes and
	// never syncs VRAM (we may be called from inside the command engine).

	// With the display off the output is border only, VRAM is not read.
	if (!drawFrame || !displayEnabled ||
	    accuracy == RenderSettings::Accuracy::SCREEN) {
		return;
	}
	// A command engine loop can overshoot its sync limit by less than one
	// step; clamp so we never go past the end of this frame.
	int ticks = std::min(vdp.getUCTicksThisFrame(time),
	                     V9990DisplayTiming::getUCTicksPerFrame(vdp.isPalTiming()));
	// Whole lines only: at most one extra draw call per scanline. The line
	// currently being drawn will use the new data (at most one line off).
	int line = ticks / V9990DisplayTiming::UC_TICKS_PER_LINE;
	if (line > lastY) renderTo(0, line);
}

void V9990PixelRenderer::subdivide(int fromX, int fromY, int toX, int toY,
                                   int clipL, int clipR, DrawType drawType)
{
	// partial first line
	if (fromX > clipL) {
		if (fromX < clipR) {
			bool atEnd = (fromY != toY) || (toX >= clipR);
			draw(fromX, fromY, (atEnd ? clipR : toX), fromY + 1,
			     drawType);
		}
		if (fromY == toY) return;
		fromY++;
	}

	bool drawLast = false;
	if (toX >= clipR) {
		toY++;
	} else if (toX > clipL) {
		drawLast = true;
	}
	// full middle lines
	if (fromY < toY) {
		draw(clipL, fromY, clipR, toY, drawType);
	}

	// partial last line
	if (drawLast) draw(clipL, toY, toX, toY + 1, drawType);
}

void V9990PixelRenderer::draw(int fromX, int fromY, int toX, int toY,
                              DrawType type)
{
	if (type == DRAW_BORDER) {
		rasterizer->drawBorder(fromX, fromY, toX, toY);

	} else {
		assert(type == DRAW_DISPLAY);

		int displayX  = fromX - vdp.getLeftBorder();
		int displayY  = fromY - vdp.getTopBorder();
		int displayYA = fromY - verticalOffsetA;
		int displayYB = fromY - verticalOffsetB;

		rasterizer->drawDisplay(fromX, fromY, toX, toY,
		                        displayX,
		                        displayY, displayYA, displayYB);
	}
}

void V9990PixelRenderer::updateDisplayEnabled(bool enabled, EmuTime time)
{
	sync(time, true);
	displayEnabled = enabled;
}

void V9990PixelRenderer::setDisplayMode(V9990DisplayMode mode, EmuTime time)
{
	sync(time);
	rasterizer->setDisplayMode(mode);
}

void V9990PixelRenderer::updatePalette(int index, uint8_t r, uint8_t g, uint8_t b, bool ys,
                                       EmuTime time)
{
	if (displayEnabled) {
		sync(time);
	} else {
		// TODO only sync if border color changed
		sync(time);
	}
	rasterizer->setPalette(index, r, g, b, ys);
}
void V9990PixelRenderer::paletteSnow(int index, EmuTime time)
{
	// The snow starts at the position of the beam, that position is only
	// known to the rasterizer when rendering is pixel accurate.
	if (!drawFrame || (accuracy != RenderSettings::Accuracy::PIXEL) ||
	    !paletteSnowSetting->getBoolean()) {
		return;
	}
	// Draw everything before this access without snow (but with the snow
	// of an earlier access).
	sync(time);

	// From here on, for a short time, draw with snow. No need to check
	// whether the beam is in a visible part of the screen or whether the
	// pixels there actually use the palette: the rasterizer handles that.
	snowIndex = index;
	// Note: this can be past the end of the frame. Then renderUntil() never
	// gets there, instead frameStart() ends the snow.
	int endTicks = vdp.getUCTicksThisFrame(time) + SNOW_DURATION;
	snowEndX = endTicks % V9990DisplayTiming::UC_TICKS_PER_LINE;
	snowEndY = endTicks / V9990DisplayTiming::UC_TICKS_PER_LINE;
}
void V9990PixelRenderer::updateSuperimposing(bool enabled, EmuTime time)
{
	sync(time);
	rasterizer->setSuperimpose(enabled);
}
void V9990PixelRenderer::setColorMode(V9990ColorMode mode, EmuTime time)
{
	sync(time);
	rasterizer->setColorMode(mode);
}

void V9990PixelRenderer::updateBackgroundColor(int /*index*/, EmuTime time)
{
	sync(time);
}

void V9990PixelRenderer::updateScrollAX(EmuTime time)
{
	if (displayEnabled) sync(time);
}
void V9990PixelRenderer::updateScrollBX(EmuTime time)
{
	// TODO only in P1 mode
	if (displayEnabled) sync(time);
}
void V9990PixelRenderer::updateScrollAYLow(EmuTime time)
{
	if (displayEnabled) {
		sync(time);
		// happens in all display modes (verified)
		// TODO high byte still seems to be wrong .. need to investigate
		verticalOffsetA = lastY;
	}
}
void V9990PixelRenderer::updateScrollBYLow(EmuTime time)
{
	// TODO only in P1 mode
	if (displayEnabled) {
		sync(time);
		// happens in all display modes (verified)
		// TODO high byte still seems to be wrong .. need to investigate
		verticalOffsetB = lastY;
	}
}
void V9990PixelRenderer::updateLayerDisable(EmuTime time)
{
	if (displayEnabled) sync(time);
}

void V9990PixelRenderer::update(const Setting& setting) noexcept
{
	assert(&setting == one_of(&renderSettings.getMinFrameSkipSetting(),
	                          &renderSettings.getMaxFrameSkipSetting()));
	(void)setting;
	// Force drawing of frame
	frameSkipCounter = 999;
}

} // namespace openmsx
