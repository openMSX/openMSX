// SPDX-License-Identifier: GPL-2.0-or-later
#include "SMSVDPDummyRenderer.hh"

namespace openmsx {

PostProcessor* SMSVDPDummyRenderer::getPostProcessor() const
{
	return nullptr;
}

bool SMSVDPDummyRenderer::isActive() const
{
	return false;
}

void SMSVDPDummyRenderer::frameStart(EmuTime /*time*/)
{
}

void SMSVDPDummyRenderer::frameEnd(EmuTime /*time*/)
{
}

void SMSVDPDummyRenderer::reInit()
{
}

void SMSVDPDummyRenderer::drawLine(unsigned /*y*/, std::span<const uint8_t, 320> /*paletteIndices*/)
{
}

} // namespace openmsx
