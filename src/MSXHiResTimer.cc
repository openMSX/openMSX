// SPDX-License-Identifier: GPL-2.0-or-later
#include "MSXHiResTimer.hh"

#include "serialize.hh"

#include "narrow.hh"

namespace openmsx {

MSXHiResTimer::MSXHiResTimer(const DeviceConfig& config)
	: MSXDevice(config)
	, reference(getCurrentTime())
{
	reset(getCurrentTime());
}

void MSXHiResTimer::reset(EmuTime time)
{
	reference.reset(time);
	latchedValue = 0;
}

void MSXHiResTimer::writeIO(uint16_t /*port*/, byte /*value*/, EmuTime time)
{
	// write to any port will reset the counter
	reference.advance(time);
}

byte MSXHiResTimer::readIO(uint16_t port, EmuTime time)
{
	if ((port & 3) == 0) {
		// reading port 0 will latch the current counter value
		latchedValue = narrow_cast<unsigned>(reference.getTicksTill(time));
	}
	// reading port {0, 1, 2, 3} will read bits {0-7, 8-15, 16-23, 24-32}
	// of the counter
	return narrow_cast<byte>(latchedValue >> (8 * (port & 3)));
}

byte MSXHiResTimer::peekIO(uint16_t port, EmuTime time) const
{
	unsigned tmp = (port & 3) ? latchedValue : narrow_cast<unsigned>(reference.getTicksTill(time));
	return narrow_cast<byte>(tmp >> (8 * (port & 3)));
}

template<typename Archive>
void MSXHiResTimer::serialize(Archive& ar, unsigned /*version*/)
{
	ar.template serializeBase<MSXDevice>(*this);
	ar.serialize("reference",    reference,
	             "latchedValue", latchedValue);
}
INSTANTIATE_SERIALIZE_METHODS(MSXHiResTimer);
REGISTER_MSXDEVICE(MSXHiResTimer, "HiResTimer");

} // namespace openmsx
