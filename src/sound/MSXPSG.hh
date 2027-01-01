// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef MSXPSG_HH
#define MSXPSG_HH

#include "AY8910.hh"
#include "AY8910Periphery.hh"

#include "MSXDevice.hh"
#include "TclCallback.hh"
#include "serialize_meta.hh"

#include <array>

namespace openmsx {

class CassettePortInterface;
class RenShaTurbo;
class JoystickPortIf;

class MSXPSG final : public MSXDevice, public AY8910Periphery
{
public:
	explicit MSXPSG(const DeviceConfig& config);
	~MSXPSG() override;

	void reset(EmuTime time) override;
	void powerDown(EmuTime time) override;
	[[nodiscard]] byte readIO(uint16_t port, EmuTime time) override;
	[[nodiscard]] byte peekIO(uint16_t port, EmuTime time) const override;
	void writeIO(uint16_t port, byte value, EmuTime time) override;

	template<typename Archive>
	void serialize(Archive& ar, unsigned version);

private:
	// AY8910Periphery: port A input, port B output
	[[nodiscard]] byte readA(EmuTime time) override;
	[[nodiscard]] byte peekA(EmuTime time) const override;
	void writeB(byte value, EmuTime time) override;
	uint8_t adjustDirectionBits(uint8_t reg7) override;

	[[nodiscard]] byte combinePortA(byte joystick, EmuTime time) const;

private:
	CassettePortInterface& cassette;
	RenShaTurbo& renShaTurbo;

	std::array<JoystickPortIf*, 2> ports;
	TclCallback directionsCallback;
	int selectedPort = 0;
	int registerLatch;
	byte prev = 255;
	const byte keyLayout; // 0x40 or 0x00
	const byte addressMask; // controls address mirroring
	const bool ignorePortDirections;
	AY8910 ay8910; // must come after initialisation of most stuff above
};
SERIALIZE_CLASS_VERSION(MSXPSG, 2);

} // namespace openmsx

#endif
