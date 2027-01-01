// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef CONFIGEXCEPTION_HH
#define CONFIGEXCEPTION_HH

#include "MSXException.hh"

namespace openmsx {

class ConfigException : public MSXException
{
public:
	using MSXException::MSXException;
};

} // namespace openmsx

#endif
