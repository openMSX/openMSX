// SPDX-License-Identifier: GPL-2.0-or-later
#include "PanasonicRam.hh"

#include "PanasonicMemory.hh"

#include "MSXMotherBoard.hh"
#include "serialize.hh"

namespace openmsx {

PanasonicRam::PanasonicRam(const DeviceConfig& config)
	: MSXMemoryMapperBase(config)
	, panasonicMemory(getMotherBoard().getPanasonicMemory())
{
	panasonicMemory.registerRam(checkedRam.getUncheckedRam());
}

void PanasonicRam::writeMem(uint16_t address, byte value, EmuTime /*time*/)
{
	unsigned addr = calcAddress(address);
	if (panasonicMemory.isWritable(addr)) {
		checkedRam.write(addr, value);
	}
}

byte* PanasonicRam::getWriteCacheLine(uint16_t start)
{
	unsigned addr = calcAddress(start);
	if (panasonicMemory.isWritable(addr)) {
		return checkedRam.getWriteCacheLine(addr);
	} else {
		return unmappedWrite.data();
	}
}

void PanasonicRam::writeIO(uint16_t port, byte value, EmuTime time)
{
	MSXMemoryMapperBase::writeIOImpl(port, value, time);
	byte page = port & 3;
	unsigned addr = segmentOffset(page);
	if (byte* data = checkedRam.getRWCacheLines(addr, 0x4000)) {
		const byte* rData = data;
		byte* wData = panasonicMemory.isWritable(addr) ? data : unmappedWrite.data();
		fillDeviceRWCache(page * 0x4000, 0x4000, rData, wData);
	} else {
		invalidateDeviceRWCache(page * 0x4000, 0x4000);
	}
}

template<typename Archive>
void PanasonicRam::serialize(Archive& ar, unsigned /*version*/)
{
	ar.template serializeBase<MSXMemoryMapperBase>(*this);
}
INSTANTIATE_SERIALIZE_METHODS(PanasonicRam);
REGISTER_MSXDEVICE(PanasonicRam, "PanasonicRam");

} // namespace openmsx
