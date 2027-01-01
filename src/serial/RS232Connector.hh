// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef RS232CONNECTOR_HH
#define RS232CONNECTOR_HH

#include "Connector.hh"
#include "SerialDataInterface.hh"
#include "serialize_meta.hh"

namespace openmsx {

class RS232Device;

class RS232Connector : public Connector, public SerialDataInterface
{
public:
	[[nodiscard]] RS232Device& getPluggedRS232Dev() const;

	// Connector
	[[nodiscard]] zstring_view getDescription() const final;
	[[nodiscard]] zstring_view getClass() const final;

	// input (SerialDataInterface)
	void setDataBits(DataBits bits) override = 0;
	void setStopBits(StopBits bits) override = 0;
	void setParityBit(bool enable, Parity parity) override = 0;
	void recvByte(uint8_t value, EmuTime time) override = 0;
	[[nodiscard]] virtual bool ready() = 0;
	[[nodiscard]] virtual bool acceptsData() = 0;
	[[nodiscard]] virtual bool directByteDelivery() const { return false; }

	template<typename Archive>
	void serialize(Archive& ar, unsigned version);

protected:
	RS232Connector(PluggingController& pluggingController,
	               std::string name);
	~RS232Connector() = default;
};

REGISTER_BASE_CLASS(RS232Connector, "rs232connector");

} // namespace openmsx

#endif
