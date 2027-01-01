// SPDX-License-Identifier: GPL-2.0-or-later
#include "ResampleTrivial.hh"

#include "ResampledSoundDevice.hh"

namespace openmsx {

ResampleTrivial::ResampleTrivial(ResampledSoundDevice& input_)
	: ResampleAlgo(input_)
{
}

bool ResampleTrivial::generateOutputImpl(float* dataOut, size_t num,
                                         EmuTime /*time*/)
{
	getEmuClock() += num;
	return input.generateInput(dataOut, num);
}

} // namespace openmsx
