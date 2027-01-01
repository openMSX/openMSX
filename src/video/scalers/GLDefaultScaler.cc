// SPDX-License-Identifier: GPL-2.0-or-later
#include "GLDefaultScaler.hh"

namespace openmsx {

GLDefaultScaler::GLDefaultScaler()
	: GLScaler("default")
{
}

void GLDefaultScaler::scaleImage(
	gl::Texture& src, gl::Texture* superImpose,
	unsigned srcStartY, unsigned srcEndY, unsigned srcWidth,
	unsigned dstStartY, unsigned dstEndY, unsigned dstWidth,
	unsigned logSrcHeight)
{
	setup(superImpose != nullptr);
	execute(src, superImpose,
	        srcStartY, srcEndY, srcWidth,
	        dstStartY, dstEndY, dstWidth,
	        logSrcHeight);
}

} // namespace openmsx
