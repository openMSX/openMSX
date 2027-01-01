// SPDX-License-Identifier: GPL-2.0-or-later
#include "MidiInDevice.hh"

namespace openmsx {

zstring_view MidiInDevice::getClass() const
{
	return "midi in";
}

} // namespace openmsx
