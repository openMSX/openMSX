// SPDX-License-Identifier: GPL-2.0-or-later
#include "RomColecoMegaCart.hh"

#include "CacheLine.hh"
#include "narrow.hh"
#include "serialize.hh"

// information source:
// https://github.com/openMSX/openMSX/files/2118720/MegaCart.FAQ.V1-2.pdf

namespace openmsx {

RomColecoMegaCart::RomColecoMegaCart(const DeviceConfig& config, Rom&& rom_)
	: Rom16kBBlocks(config, std::move(rom_))
{
	rom.check(Rom::SizeCheck().oneOf(0x20000, 0x40000, 0x80000, 0x100000));
	reset(EmuTime::dummy());
}

void RomColecoMegaCart::reset(EmuTime /*time*/)
{
	setUnmapped(0);
	setUnmapped(1);
	// The first 16K of the cartridge (CV 8000h-BFFFh) is fixed and will
	// always contain the highest/last 16K segment of the EPROM.
	setRom(2, unsigned(-1)); // select last block
	setRom(3, 0);
	invalidateDeviceRCache(0xFFC0 & CacheLine::HIGH, CacheLine::SIZE);
}

byte RomColecoMegaCart::peekMem(uint16_t address, EmuTime time) const
{
	if (address >= 0xFFC0) {
		unsigned numBlocks = narrow<unsigned>(rom.size() / Rom16kBBlocks::BANK_SIZE);
		unsigned block = address & (numBlocks - 1);
		return rom[block * Rom16kBBlocks::BANK_SIZE +
		           (address & Rom16kBBlocks::BANK_MASK)];
	}
	return Rom16kBBlocks::peekMem(address, time);
}

byte RomColecoMegaCart::readMem(uint16_t address, EmuTime time)
{
	// The last 64 locations will switch banks (FFC0-FFFF). If you have
	// fewer than 64 banks, then the strobe addresses simply repeat where
	// they end. If you have 16 banks, then bank 0 can be strobed at FFC0,
	// FFD0, FFE0, or FFF0.
	if (address >= 0xFFC0) {
		setRom(3, address); // mirroring is handled in superclass
		invalidateDeviceRCache(0xFFC0 & CacheLine::HIGH, CacheLine::SIZE);
	}
	return Rom16kBBlocks::readMem(address, time);
}

const byte* RomColecoMegaCart::getReadCacheLine(uint16_t start) const
{
	if (start >= (0xFFC0 & CacheLine::HIGH)) {
		return nullptr;
	} else {
		return Rom16kBBlocks::getReadCacheLine(start);
	}
}

REGISTER_MSXDEVICE(RomColecoMegaCart, "RomColecoMegaCart");

} // namespace openmsx
