// SPDX-License-Identifier: GPL-2.0-or-later
#include "OffScreenSurface.hh"

#include "GLUtil.hh"
#include "VisibleSurface.hh"

namespace openmsx {

OffScreenSurface::OffScreenSurface(const OutputSurface& output)
	: fboTex(true) // enable interpolation   TODO why?
{
	calculateViewPort(output.getLogicalSize(), output.getPhysicalSize());
	fboTex.resize(getPhysicalSize(), GL_RGB);
	fbo = gl::FrameBufferObject(fboTex);
	fbo.push();
}

void OffScreenSurface::saveScreenshot(const std::string& filename)
{
	VisibleSurface::saveScreenshotGL(*this, filename);
}

} // namespace openmsx
