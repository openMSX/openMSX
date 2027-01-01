// SPDX-License-Identifier: GPL-2.0-or-later
#include "PrinterPortDevice.hh"

namespace openmsx {

zstring_view PrinterPortDevice::getClass() const
{
	return "Printer Port";
}

} // namespace openmsx
