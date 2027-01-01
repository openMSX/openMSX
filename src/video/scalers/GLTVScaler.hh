// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef GLTVSCALER_HH
#define GLTVSCALER_HH

#include "GLScaler.hh"
#include "GLUtil.hh"
#include <array>

namespace openmsx {

class RenderSettings;

class GLTVScaler final : public GLScaler
{
public:
	explicit GLTVScaler(RenderSettings& renderSettings);

	void scaleImage(
		gl::Texture& src, gl::Texture* superImpose,
		unsigned srcStartY, unsigned srcEndY, unsigned srcWidth,
		unsigned dstStartY, unsigned dstEndY, unsigned dstWidth,
		unsigned logSrcHeight) override;

private:
	RenderSettings& renderSettings;
	std::array<GLint, 2> unifMinScanline;
	std::array<GLint, 2> unifSizeVariance;
};

} // namespace openmsx

#endif // GLTVSCALER_HH
