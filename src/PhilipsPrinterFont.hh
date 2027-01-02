/** \file PhilipsPrinterFont.hh
 * Fonts of the Philips VW0030 and NMS 1431 matrix printers.
 */

#ifndef PHILIPS_PRINTER_FONT_HH
#define PHILIPS_PRINTER_FONT_HH

#include <array>
#include <cstdint>
#include <span>

namespace openmsx {

// The fonts contain the international MSX character set. Exceptions:
//  0x00-0x1F  the special symbols (selected with a SOH prefix)
//  0x00       '0' without slash
//  0x30       '0' with slash

/** Standard quality: columns are 1/120 inch apart (in pica). */
struct PhilipsStandardGlyph {
	uint8_t columns;
	uint8_t width; // proportional width, in columns
	bool descender; // printed 1 dot lower
	std::array<uint8_t, 11> data; // highest bit is the top dot
};

/** Letter quality: columns are 1/240 inch apart (in pica).
 * Printed in two passes, the 2nd one is half a dot lower. */
struct PhilipsLetterQualityGlyph {
	uint8_t columns;
	uint8_t width; // proportional width, in columns
	bool descender; // printed 1 dot lower
	std::array<uint16_t, 23> data; // high byte: 1st pass, low byte: 2nd pass
};

[[nodiscard]] std::span<const PhilipsStandardGlyph, 256> getPhilipsStandardFont();
[[nodiscard]] std::span<const PhilipsLetterQualityGlyph, 256> getPhilipsLetterQualityFont();

} // namespace openmsx

#endif
