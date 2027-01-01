// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef DUMMYJOYSTICK_HH
#define DUMMYJOYSTICK_HH

#include "JoystickDevice.hh"

namespace openmsx {

class DummyJoystick final : public JoystickDevice
{
public:
	[[nodiscard]] uint8_t peek(EmuTime time) const override;
	void write(uint8_t value, EmuTime time) override;
	[[nodiscard]] zstring_view getDescription() const override;
	void plugHelper(Connector& connector, EmuTime time) override;
	void unplugHelper(EmuTime time) override;
};

} // namespace openmsx

#endif
