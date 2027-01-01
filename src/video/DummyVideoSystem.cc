// SPDX-License-Identifier: GPL-2.0-or-later
#include "DummyVideoSystem.hh"

#include "LDRasterizer.hh"
#include "Rasterizer.hh"
#include "SMSVDPRasterizer.hh"
#include "V9990Rasterizer.hh"

#include "unreachable.hh"

#include "components.hh"

namespace openmsx {

std::unique_ptr<Rasterizer> DummyVideoSystem::createRasterizer(VDP& /*vdp*/)
{
	UNREACHABLE;
}

std::unique_ptr<V9990Rasterizer> DummyVideoSystem::createV9990Rasterizer(
	V9990& /*vdp*/)
{
	UNREACHABLE;
}

std::unique_ptr<SMSVDPRasterizer> DummyVideoSystem::createSMSVDPRasterizer(
	SMSVDP& /*vdp*/)
{
	UNREACHABLE;
}

#if COMPONENT_LASERDISC
std::unique_ptr<LDRasterizer> DummyVideoSystem::createLDRasterizer(
	LaserdiscPlayer& /*ld*/)
{
	UNREACHABLE;
}
#endif

void DummyVideoSystem::flush()
{
}

std::optional<gl::ivec2> DummyVideoSystem::getMouseCoord()
{
	return {};
}

std::optional<gl::vec2> DummyVideoSystem::getMsxPixelSize()
{
	return {};
}

OutputSurface* DummyVideoSystem::getOutputSurface()
{
	return nullptr;
}

void DummyVideoSystem::showCursor(Cursor /*cursor*/)
{
}

void DummyVideoSystem::updateCursor()
{
}

bool DummyVideoSystem::getCursorEnabled()
{
	return false;
}

std::string DummyVideoSystem::getClipboardText()
{
	return "";
}

void DummyVideoSystem::setClipboardText(zstring_view /*text*/)
{
}

std::optional<gl::ivec2> DummyVideoSystem::getWindowPosition()
{
	return {};
}

void DummyVideoSystem::setWindowPosition(gl::ivec2 /*pos*/)
{
}

void DummyVideoSystem::repaint()
{
}

} // namespace openmsx
