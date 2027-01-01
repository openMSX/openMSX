// SPDX-License-Identifier: GPL-2.0-or-later
#include "EmuTime.hh"

#include <iostream>

namespace openmsx {

std::ostream& operator<<(std::ostream& os, EmuTime time)
{
	os << time.time;
	return os;
}

} // namespace openmsx
