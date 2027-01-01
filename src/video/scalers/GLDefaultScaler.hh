// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef GLDEFAULTSCALER_HH
#define GLDEFAULTSCALER_HH

#include "GLScaler.hh"

namespace openmsx {

class GLDefaultScaler final : public GLScaler
{
public:
	GLDefaultScaler();

	void scaleImage(
		gl::Texture& src, gl::Texture* superImpose,
		unsigned srcStartY, unsigned srcEndY, unsigned srcWidth,
		unsigned dstStartY, unsigned dstEndY, unsigned dstWidth,
		unsigned logSrcHeight) override;
};

} // namespace openmsx

#endif // GLDEFAULTSCALER_HH
