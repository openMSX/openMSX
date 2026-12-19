#ifndef IMGUI_RETROACHIEVEMENTS_HH
#define IMGUI_RETROACHIEVEMENTS_HH

#include "ImGuiPart.hh"

#include <string>

namespace openmsx {

class ImGuiRetroAchievements final : public ImGuiPart
{
public:
	explicit ImGuiRetroAchievements(ImGuiManager& manager);

	[[nodiscard]] zstring_view iniName() const override { return "RetroAchievements"; }
	void save(ImGuiTextBuffer& buf) override;
	void loadLine(std::string_view name, zstring_view value) override;
	void paint(MSXMotherBoard* motherBoard) override;

public:
	bool show = false;

private:
	std::string scrolledFor; // set for which the first locked one was scrolled into view

	static constexpr auto persistentElements = std::tuple{
		PersistentElement{"show", &ImGuiRetroAchievements::show}
	};
};

} // namespace openmsx

#endif
