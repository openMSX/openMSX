// SPDX-License-Identifier: GPL-2.0-or-later
#include "DummyJoystick.hh"

namespace openmsx {

uint8_t DummyJoystick::peek(EmuTime /*time*/) const
{
	return 0x3F;
}

void DummyJoystick::write(uint8_t /*value*/, EmuTime /*time*/)
{
	// do nothing
}

zstring_view DummyJoystick::getDescription() const
{
	return {};
}

void DummyJoystick::plugHelper(Connector& /*connector*/,
                               EmuTime /*time*/)
{
}

void DummyJoystick::unplugHelper(EmuTime /*time*/)
{
}

} // namespace openmsx
