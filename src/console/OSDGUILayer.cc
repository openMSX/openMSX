// SPDX-License-Identifier: GPL-2.0-or-later
#include "OSDGUILayer.hh"

#include "OSDGUI.hh"
#include "OSDTopWidget.hh"

namespace openmsx {

OSDGUILayer::OSDGUILayer(OSDGUI& gui_)
	: Layer(Coverage::PARTIAL, ZIndex::OSDGUI)
	, gui(gui_)
{
}

OSDGUILayer::~OSDGUILayer()
{
	getGUI().getTopWidget().invalidateRecursive();
}

void OSDGUILayer::paint(OutputSurface& output)
{
	auto& top = getGUI().getTopWidget();
	top.paintRecursive(output);
	top.showAllErrors();
}

} // namespace openmsx
