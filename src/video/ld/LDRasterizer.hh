// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef LDRASTERIZER_HH
#define LDRASTERIZER_HH

#include "EmuTime.hh"

namespace openmsx {

class PostProcessor;
class RawFrame;

class LDRasterizer
{
public:
	virtual ~LDRasterizer() = default;
	[[nodiscard]] virtual PostProcessor* getPostProcessor() const = 0;
	virtual void frameStart(EmuTime time) = 0;
	virtual void drawBlank(int r, int g, int b) = 0;
	[[nodiscard]] virtual RawFrame* getRawFrame() = 0;

protected:
	LDRasterizer() = default;
};

} // namespace openmsx

#endif
