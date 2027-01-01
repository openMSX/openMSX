// SPDX-License-Identifier: GPL-2.0-or-later
#include "CassetteDevice.hh"

namespace openmsx {

zstring_view CassetteDevice::getClass() const
{
	return "Cassette Port";
}

} // namespace openmsx
