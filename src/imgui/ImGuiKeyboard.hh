// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef IMGUI_KEYBOARD_HH
#define IMGUI_KEYBOARD_HH

#include "ImGuiPart.hh"

#include <cstdint>
#include <string>
#include <vector>

namespace openmsx {

class ImGuiKeyboard final : public ImGuiPart
{
public:
	using ImGuiPart::ImGuiPart;

	[[nodiscard]] zstring_view iniName() const override { return "virtual keyboard"; }
	void save(ImGuiTextBuffer& buf) override;
	void loadLine(std::string_view name, zstring_view value) override;
	void paint(MSXMotherBoard* motherBoard) override;

public:
	bool show = false;

private:
	// The labels of the keys, in the order of the key table. They come from
	// the unicodemap of the machine, so are only recalculated for another
	// machine, or (for 'modLabels') when other modifiers are active.
	std::string labelsMachineID;
	uint8_t labelsModifiers = 0;
	std::vector<std::string> labels; // without modifiers
	std::vector<std::string> modLabels; // with 'labelsModifiers'

	static constexpr auto persistentElements = std::tuple{
		PersistentElement{"show", &ImGuiKeyboard::show}
	};
};

} // namespace openmsx

#endif
