// SPDX-License-Identifier: GPL-2.0-or-later
//

#ifndef ROMMULTIROM_HH
#define ROMMULTIROM_HH

#include "RomBlocks.hh"

namespace openmsx {

class RomMultiRom final : public Rom16kBBlocks
{
public:
	RomMultiRom(const DeviceConfig& config, Rom&& rom);

	void reset(EmuTime time) override;

	template<typename Archive>
	void serialize(Archive& ar, unsigned version);

private:
	byte counter = 7;
};

} // namespace openmsx

#endif
