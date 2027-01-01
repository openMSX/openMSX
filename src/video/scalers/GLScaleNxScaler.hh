// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef GLSCALENXSCALER_HH
#define GLSCALENXSCALER_HH

#include "GLScaler.hh"

namespace openmsx {

class GLScaleNxScaler final : public GLScaler
{
public:
	explicit GLScaleNxScaler(GLScaler& fallback);

	void scaleImage(
		gl::Texture& src, gl::Texture* superImpose,
		unsigned srcStartY, unsigned srcEndY, unsigned srcWidth,
		unsigned dstStartY, unsigned dstEndY, unsigned dstWidth,
		unsigned logSrcHeight) override;

private:
	GLScaler& fallback;
};

} // namespace openmsx

#endif // GLSCALENXSCALER_HH
