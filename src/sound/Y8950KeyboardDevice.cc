// SPDX-License-Identifier: GPL-2.0-or-later
#include "Y8950KeyboardDevice.hh"

namespace openmsx {

zstring_view Y8950KeyboardDevice::getClass() const
{
	return "Y8950 Keyboard Port";
}

} // namespace openmsx
