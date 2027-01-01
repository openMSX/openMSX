// SPDX-License-Identifier: GPL-2.0-or-later
#include "CommandException.hh"

namespace openmsx {

SyntaxError::SyntaxError()
	: CommandException("Syntax error")
{
}

} // namespace openmsx
