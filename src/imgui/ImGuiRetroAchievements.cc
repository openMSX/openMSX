#include "ImGuiRetroAchievements.hh"

#include "ImGuiCpp.hh"
#include "ImGuiManager.hh"
#include "ImGuiUtils.hh"

#include "MSXMotherBoard.hh"
#include "RetroAchievements.hh"
#include "TclObject.hh"

#include "StringOp.hh"
#include "narrow.hh"
#include "stl.hh"
#include "strCat.hh"
#include "utf8_unchecked.hh"

#include <algorithm>
#include <optional>
#include <tuple>
#include <vector>

namespace openmsx {

ImGuiRetroAchievements::ImGuiRetroAchievements(ImGuiManager& manager_)
	: ImGuiPart(manager_)
{
}

void ImGuiRetroAchievements::save(ImGuiTextBuffer& buf)
{
	savePersistent(buf, *this, persistentElements);
}

void ImGuiRetroAchievements::loadLine(std::string_view name, zstring_view value)
{
	loadOnePersistent(name, value, *this, persistentElements);
}

// Rich presence scripts often contain emoji: leave out the characters that
// the font doesn't have, and a space next to such a character when it would
// otherwise double (or start or end) the text. Other spaces stay.
[[nodiscard]] static std::string printable(std::string_view text)
{
	auto* font = ImGui::GetFont();
	std::string result;
	bool dropped = false; // the previous character was left out
	const auto* it = text.data();
	const auto* end = it + text.size();
	while (it != end) {
		const auto* start = it;
		auto c = utf8::unchecked::next(it);
		bool ok = (c < 0x80) ? (c >= 0x20)
		        : (c <= IM_UNICODE_CODEPOINT_MAX && font->IsGlyphInFont(ImWchar(c)));
		if (!ok) {
			dropped = true;
			continue;
		}
		if (c == ' ' && dropped && (result.empty() || result.back() == ' ')) continue;
		dropped = false;
		result.append(start, it);
	}
	if (dropped) StringOp::trimRight(result, ' ');
	return result;
}

namespace {
struct Row {
	const RetroAchievements::Achievement* a;
	std::optional<RetroAchievements::Progress> progress;

	// "Unlocked / progress" column: unlocked ones first (by date), then the
	// locked ones, the furthest first.
	[[nodiscard]] auto stateKey() const {
		float done = progress ? float(progress->value) / float(progress->target) : 0.0f;
		return std::tuple(a->unlocked ? 0 : 1, a->unlocked ? a->unlockDate : std::string{}, -done);
	}
};
}

static void sortRows(std::vector<Row>& rows)
{
	// 'rows' is rebuilt every frame: always (re)apply the sort.
	const auto* sortSpecs = ImGui::TableGetSortSpecs();
	if (!sortSpecs || (sortSpecs->SpecsCount == 0)) return; // the order of the set
	switch (sortSpecs->Specs->ColumnIndex) {
	case 0: sortUpDown_String(rows, sortSpecs, [](const Row& r) { return std::string_view(r.a->title); }); break;
	case 1: sortUpDown_String(rows, sortSpecs, [](const Row& r) { return std::string_view(r.a->description); }); break;
	case 2: sortUpDown_T(rows, sortSpecs, [](const Row& r) { return r.a->points; }); break;
	case 3: sortUpDown_T(rows, sortSpecs, &Row::stateKey); break;
	default: break;
	}
}

void ImGuiRetroAchievements::paint(MSXMotherBoard* motherBoard)
{
	if (!show) return;
	if (!motherBoard) return;

	std::optional<TclObject> command;
	ImGui::SetNextWindowSize(gl::vec2{40, 25} * ImGui::GetFontSize(), ImGuiCond_FirstUseEver);
	im::Window("RetroAchievements", &show, [&] {
		auto& ra = motherBoard->getRetroAchievements();

		if (!ra.isActive() && !ra.isAutoload()) {
			ImGui::TextUnformatted("Achievements are off.");
			if (ImGui::Button("Switch on")) command = TclObject("achievements autoload");
			simpleToolTip("Load the achievement set for the inserted game, now and at each boot "
			              "(same as 'achievements autoload').");
			return;
		}
		if (ra.isAutoload()) {
			ImGui::TextUnformatted("Autoload is on.");
			ImGui::SameLine();
			if (ImGui::SmallButton("Switch off")) command = TclObject("achievements unload");
		} else {
			if (ImGui::SmallButton("Stop")) command = TclObject("achievements unload");
		}
		if (!ra.isActive()) {
			// autoload, but no set for the inserted game
			ImGui::TextWrapped("%s", ra.getAutoloadResult().c_str());
			return;
		}

		ImGui::Separator();
		ImGui::TextUnformatted(ra.getTitle());
		if (auto rp = printable(ra.getRichPresence()); !rp.empty()) {
			ImGui::TextWrapped("%s", rp.c_str());
		}
		const auto& all = ra.getAchievements();
		auto unlocked = std::ranges::count_if(all, &RetroAchievements::Achievement::unlocked);
		auto pointsAll = sum(all, &RetroAchievements::Achievement::points);
		auto pointsUnlocked = sum(all, [](const auto& a) { return a.unlocked ? a.points : 0u; });
		ImGui::Text("%d of %d unlocked, %u of %u points",
		            narrow<int>(unlocked), narrow<int>(all.size()), pointsUnlocked, pointsAll);

		// After loading a set (or opening the window), scroll the first
		// locked achievement into view.
		auto setKey = strCat(ra.getTitle(), '/', all.size());
		bool scroll = ImGui::IsWindowAppearing() || (setKey != scrolledFor);
		scrolledFor = setKey;

		std::vector<Row> rows;
		rows.reserve(all.size());
		for (const auto& a : all) {
			rows.push_back(Row{&a, a.unlocked ? std::nullopt : ra.getProgress(a.id)});
		}

		int flags = ImGuiTableFlags_RowBg |
		            ImGuiTableFlags_BordersV |
		            ImGuiTableFlags_BordersOuter |
		            ImGuiTableFlags_Resizable |
		            ImGuiTableFlags_Sortable |
		            ImGuiTableFlags_SortTristate |
		            ImGuiTableFlags_ScrollY;
		im::Table("##achievements", 4, flags, [&] {
			ImGui::TableSetupScrollFreeze(0, 1);
			ImGui::TableSetupColumn("Achievement", ImGuiTableColumnFlags_WidthStretch, 2.0f);
			ImGui::TableSetupColumn("Description", ImGuiTableColumnFlags_WidthStretch, 3.0f);
			ImGui::TableSetupColumn("Points", ImGuiTableColumnFlags_WidthFixed);
			ImGui::TableSetupColumn("Unlocked / progress", ImGuiTableColumnFlags_WidthStretch, 2.0f);
			ImGui::TableHeadersRow();
			sortRows(rows);
			for (const auto& row : rows) {
				const auto& a = *row.a;
				ImGui::TableNextRow();
				if (scroll && !a.unlocked) {
					ImGui::SetScrollHereY(0.25f);
					scroll = false;
				}
				im::StyleColor(!a.unlocked, ImGuiCol_Text, getColor(imColor::TEXT_DISABLED), [&] {
					if (ImGui::TableNextColumn()) ImGui::TextUnformatted(a.title);
					if (ImGui::TableNextColumn()) ImGui::TextWrapped("%s", a.description.c_str());
					if (ImGui::TableNextColumn()) ImGui::Text("%u", a.points);
				});
				if (ImGui::TableNextColumn()) {
					if (a.unlocked) {
						ImGui::TextUnformatted(a.unlockDate.empty() ? std::string("yes") : a.unlockDate);
					} else if (const auto& p = row.progress) {
						ImGui::ProgressBar(float(p->value) / float(p->target), {-FLT_MIN, 0}, p->text.c_str());
					}
				}
			}
		});
	});
	if (command) manager.execute(*command);
}

} // namespace openmsx
