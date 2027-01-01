// SPDX-License-Identifier: GPL-2.0-or-later
#include "Probe.hh"

#include "Debugger.hh"

namespace openmsx {

ProbeBase::ProbeBase(Debugger& debugger_, std::string name_,
                     static_string_view description_)
	: debugger(debugger_)
	, name(std::move(name_))
	, description(description_)
{
	debugger.registerProbe(*this);
}

ProbeBase::~ProbeBase()
{
	debugger.unregisterProbe(*this);
}


Probe<void>::Probe(Debugger& debugger_, std::string name_,
                   static_string_view description_)
	: ProbeBase(debugger_, std::move(name_), description_)
{
}

TclObject Probe<void>::getValue() const
{
	return {};
}

TraceValue Probe<void>::getTraceValue() const
{
	return TraceValue{std::monostate{}};
}

} // namespace openmsx
