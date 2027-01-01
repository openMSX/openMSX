// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef DUMMYRS232DEVICE_HH
#define DUMMYRS232DEVICE_HH

#include "RS232Device.hh"

namespace openmsx {

class DummyRS232Device final : public RS232Device
{
public:
	void signal(EmuTime time) override;
	[[nodiscard]] zstring_view getDescription() const override;
	void plugHelper(Connector& connector, EmuTime time) override;
	void unplugHelper(EmuTime time) override;

	// SerialDataInterface (part)
	void recvByte(uint8_t value, EmuTime time) override;
};

} // namespace openmsx

#endif
