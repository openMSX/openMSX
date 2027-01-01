// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef IMGUI_SCCVIEWER_HH
#define IMGUI_SCCVIEWER_HH

#include "ImGuiPart.hh"

namespace openmsx {

class ImGuiSCCViewer final : public ImGuiPart
{
public:
	explicit ImGuiSCCViewer(ImGuiManager& manager);

	[[nodiscard]] zstring_view iniName() const override { return "SCC viewer"; }
	void save(ImGuiTextBuffer& buf) override;
	void loadLine(std::string_view name, zstring_view value) override;
	void paint(MSXMotherBoard* motherBoard) override;

public:
	bool show = false;

private:
	static constexpr auto persistentElements = std::tuple{
		PersistentElement{"show", &ImGuiSCCViewer::show}
	};
};

} // namespace openmsx

#endif
