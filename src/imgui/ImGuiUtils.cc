#include "ImGuiUtils.hh"

#include "ImGuiCpp.hh"
#include "ImGuiManager.hh"
#include "KeyMappings.hh"

#include "BooleanSetting.hh"
#include "CommandException.hh"
#include "EnumSetting.hh"
#include "FloatSetting.hh"
#include "HotKey.hh"
#include "IntegerSetting.hh"
#include "Interpreter.hh"
#include "SDLKey.hh"
#include "SymbolManager.hh"
#include "TclObject.hh"
#include "VideoSourceSetting.hh"

#include "GLUtil.hh"

#include "xrange.hh"

#include <imgui.h>
#include <imgui_stdlib.h>

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <variant>
#include <vector>

namespace openmsx {

using namespace std::literals;

void HelpMarker(std::string_view desc, float spacing)
{
	ImGui::SameLine(0.0f, spacing);
	HelpMarkerNewLine(desc);
}

void HelpMarkerNewLine(std::string_view desc)
{
	ImGui::TextDisabledUnformatted("(?)");
	simpleToolTip(desc);
}

void colorEditWithReset(const char* id, gl::vec4& color, const gl::vec4& defaultColor)
{
	ImGui::PushID(id);
	if (ImGui::ColorButton("##color", ImVec4(color.x, color.y, color.z, color.w),
			ImGuiColorEditFlags_NoAlpha | ImGuiColorEditFlags_NoTooltip)) {
		ImGui::OpenPopup("##picker");
	}
	im::Popup("##picker", [&]{
		ImGui::ColorPicker4("##picker", color.data(), ImGuiColorEditFlags_NoAlpha);
		ImGui::Separator();
		if (ImGui::Button("Reset to default")) {
			color = defaultColor;
		}
	});
	ImGui::PopID();
}

bool copyToClipboardPopup(const char* popupId, zstring_view text, function_ref<std::string()> supplier)
{
	return im::PopupContextWindow(popupId, [&]{
		if (ImGui::MenuItem(text.c_str())) {
			ImGui::SetClipboardText(supplier().c_str());
		}
	});
}

std::expected<unsigned, std::string> parseAddressExpr(
	std::string_view str, const SymbolManager& symbolManager, Interpreter& interp)
{
	if (str.empty()) return 0;

	// TODO linear search, probably OK for now, but can be improved if it turns out to be a problem
	// Note: limited to 16-bit, but larger values trigger an errors and are then handled below, so that's fine
	if (auto addr = symbolManager.parseSymbolOrValue(str)) {
		return *addr;
	}

	try {
		return TclObject(str).eval(interp).getInt(interp);
	} catch (CommandException& e) {
		return std::unexpected(e.getMessage());
	}
}

void ConfirmDialog::execute()
{
	if (doOpen) {
		doOpen = false;
		ImGui::OpenPopup(title.c_str());
	}
	im::PopupModal(title.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize, [&]{
		ImGui::TextUnformatted(text);

		bool close = false;
		if (ImGui::Button("Ok")) {
			action();
			close = true;
		}
		ImGui::SameLine();
		close |= ImGui::Button("Cancel");
		if (close) {
			ImGui::CloseCurrentPopup();
			action = {};
		}
	});
}

void ConfirmDialogTclCommand::open(std::string text_, TclObject cmd_)
{
	ConfirmDialog::open(
		std::move(text_),
		[manager = this->manager, cmd = std::move(cmd_)] { manager->executeDelayed(cmd); }
	);
}

std::string GetSettingDescription::operator()(const Setting& setting) const
{
	return std::string(setting.getDescription());
}

template<std::invocable<const Setting&> GetTooltip = GetSettingDescription>
static void settingStuff(Setting& setting, GetTooltip getTooltip = {})
{
	simpleToolTip([&] { return getTooltip(setting); });
	im::PopupContextItem([&]{
		auto defaultValue = setting.getDefaultValue();
		auto defaultString = defaultValue.getString();
		ImGui::StrCat("Default value: ", defaultString);
		if (defaultString.empty()) {
			ImGui::SameLine();
			ImGui::TextDisabledUnformatted("<empty>");
		}
		if (ImGui::Button("Restore default")) {
			try {
				setting.setValue(defaultValue);
			} catch (MSXException&) {
				// ignore
			}
			ImGui::CloseCurrentPopup();
		}
	});
}

bool Checkbox(const HotKey& hotKey, BooleanSetting& setting)
{
	std::string name(setting.getBaseName());
	return Checkbox(hotKey, name.c_str(), setting);
}
bool Checkbox(const HotKey& hotKey, const char* label, BooleanSetting& setting, function_ref<std::string(const Setting&)> getTooltip)
{
	bool value = setting.getBoolean();
	bool changed = ImGui::Checkbox(label, &value);
	try {
		if (changed) setting.setBoolean(value);
	} catch (MSXException&) {
		// ignore
	}
	settingStuff(setting, getTooltip);

	ImGui::SameLine();
	auto shortCut = getShortCutForCommand(hotKey, strCat("toggle ", setting.getBaseName()));
	auto spacing = std::max(0.0f, ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(shortCut).x);
	ImGui::SameLine(0.0f, spacing);
	ImGui::TextDisabledUnformatted(shortCut);

	return changed;
}

bool SliderInt(IntegerSetting& setting, ImGuiSliderFlags flags)
{
	std::string name(setting.getBaseName());
	return SliderInt(name.c_str(), setting, flags);
}
bool SliderInt(const char* label, IntegerSetting& setting, ImGuiSliderFlags flags)
{
	int value = setting.getInt();
	int min = setting.getMinValue();
	int max = setting.getMaxValue();
	bool changed = ImGui::SliderInt(label, &value, min, max, "%d", flags);
	try {
		if (changed) setting.setInt(value);
	} catch (MSXException&) {
		// ignore
	}
	settingStuff(setting);
	return changed;
}

bool SliderFloat(FloatSetting& setting, const char* format, ImGuiSliderFlags flags)
{
	std::string name(setting.getBaseName());
	return SliderFloat(name.c_str(), setting, format, flags);
}
bool SliderFloat(const char* label, FloatSetting& setting, const char* format, ImGuiSliderFlags flags)
{
	auto value = setting.getFloat();
	auto min = narrow_cast<float>(setting.getMinValue());
	auto max = narrow_cast<float>(setting.getMaxValue());
	bool changed = ImGui::SliderFloat(label, &value, min, max, format, flags);
	try {
		if (changed) setting.setFloat(value);
	} catch (MSXException&) {
		// ignore
	}
	settingStuff(setting);
	return changed;
}

bool InputText(Setting& setting)
{
	std::string name(setting.getBaseName());
	return InputText(name.c_str(), setting);
}
bool InputText(const char* label, Setting& setting)
{
	auto value = std::string(setting.getValue().getString());
	bool changed = ImGui::InputText(label, &value, ImGuiInputTextFlags_EnterReturnsTrue) || ImGui::IsItemDeactivatedAfterEdit();
	try {
		if (changed) setting.setValue(TclObject(value));
	} catch (MSXException&) {
		// ignore
	}
	settingStuff(setting);
	return changed;
}

void ComboBox(const char* label, Setting& setting, function_ref<std::string(const std::string&)> displayValue, EnumToolTips toolTips)
{
	const auto* enumSetting = dynamic_cast<const EnumSettingBase*>(&setting);
	assert(enumSetting);
	auto current = setting.getValue().getString();
	im::Combo(label, current.c_str(), [&]{
		for (const auto& entry : enumSetting->getMap()) {
			bool selected = entry.name == current;
			if (const auto& display = displayValue(entry.name);
			    ImGui::Selectable(display.c_str(), selected)) {
				try {
					setting.setValue(TclObject(entry.name));
				} catch (MSXException&) {
					// ignore
				}
			}
			if (auto it = std::ranges::find(toolTips, entry.name, &EnumToolTip::value);
			    it != toolTips.end()) {
				simpleToolTip(it->tip);
			}
		}
	});
	settingStuff(setting);
}
void ComboBox(const char* label, Setting& setting, EnumToolTips toolTips)
{
	ComboBox(label, setting, std::identity{}, toolTips);
}
void ComboBox(Setting& setting, EnumToolTips toolTips)
{
	std::string name(setting.getBaseName());
	ComboBox(name.c_str(), setting, toolTips);
}

void ComboBox(VideoSourceSetting& setting) // TODO share code with EnumSetting?
{
	std::string name(setting.getBaseName());
	ComboBox(name.c_str(), setting);
}
void ComboBox(const char* label, VideoSourceSetting& setting) // TODO share code with EnumSetting?
{
	auto current = setting.getValue().getString();
	im::Combo(label, current.c_str(), [&]{
		for (const auto& value : setting.getPossibleValues()) {
			bool selected = value == current;
			if (ImGui::Selectable(std::string(value).c_str(), selected)) {
				try {
					setting.setValue(TclObject(value));
				} catch (MSXException&) {
					// ignore
				}
			}
		}
	});
	settingStuff(setting);
}

const char* getComboString(int item, const char* itemsSeparatedByZeros)
{
	const char* p = itemsSeparatedByZeros;
	while (true) {
		assert(*p);
		if (item == 0) return p;
		--item;
		while (*p) ++p;
		++p;
	}
}

std::string formatTime(std::optional<double> time)
{
	if (!time) return "--:--:--.--";
	auto remainingTime = *time;
	assert(remainingTime >= 0.0);
	auto hours = int(remainingTime * (1.0 / 3600.0));
	remainingTime -= double(hours * 3600);
	auto minutes = int(remainingTime * (1.0 / 60.0));
	remainingTime -= double(minutes * 60);
	auto seconds = int(remainingTime);
	remainingTime -= double(seconds);
	auto hundreds = int(100.0 * remainingTime);

	std::string result = "00:00:00.00";
	auto insert = [&](size_t pos, unsigned value) {
		assert(value < 100);
		result[pos + 0] = char('0' + (value / 10));
		result[pos + 1] = char('0' + (value % 10));
	};
	insert(0, hours % 100);
	insert(3, minutes);
	insert(6, seconds);
	insert(9, hundreds);
	return result;
}

float calculateFade(float current, float target, float period)
{
	const auto& io = ImGui::GetIO();
	auto step = io.DeltaTime / period;
	if (target > current) {
		return std::min(target, current + step);
	} else {
		return std::max(target, current - step);
	}
}

void updateTexture(gl::Texture& tex, gl::ivec2 size, std::span<const uint32_t> pixels, bool wrap)
{
	assert(pixels.size() >= size_t(size.x) * size_t(size.y));
	if (!tex.get()) {
		tex = gl::Texture(false, wrap); // no interpolation
	}
	tex.bind();
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, size.x, size.y, 0,
	             GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
}

void updateGridTexture(gl::Texture& tex, gl::ivec2 cellSize, uint32_t color)
{
	// Reused, so that the viewers don't allocate it every frame (the GUI
	// only runs on the main thread).
	static std::vector<uint32_t> pixels;
	pixels.assign(size_t(cellSize.x) * size_t(cellSize.y), 0);
	for (auto x : xrange(cellSize.x)) pixels[x] = color;
	for (auto y : xrange(cellSize.y)) pixels[y * cellSize.x] = color;
	updateTexture(tex, cellSize, pixels, true); // with wrapping
}

void updateCheckerBoardTexture(gl::Texture& tex, uint32_t color1, uint32_t color2)
{
	std::array<uint32_t, 2 * 2> pixels = {color1, color2, color2, color1};
	updateTexture(tex, {2, 2}, pixels, true); // with wrapping
}

void drawCheckerBoard(const gl::Texture& tex, gl::vec2 size, int checkerBoardSize)
{
	if (checkerBoardSize == 0) return;
	im::ScopedTextureParams texParams; // nearest, repeat
	ImGui::Image(tex.getImGui(), size, {}, size / (4.0f * float(checkerBoardSize)));
}

void imageWithGrid(const gl::Texture& tex, gl::vec2 size, gl::vec2 uv1, gl::vec2 uv2,
                   const gl::Texture* gridTex, gl::vec2 gridCells)
{
	im::ScopedTextureParams texParams; // nearest, repeat
	auto pos = ImGui::GetCursorPos();
	ImGui::Image(tex.getImGui(), size, uv1, uv2);
	if (gridTex) {
		ImGui::SetCursorPos(pos);
		ImGui::Image(gridTex->getImGui(), size, {}, gridCells);
	}
}

void addCrosshair(ImDrawList* drawList, gl::vec2 center, gl::vec2 halfSize, ImU32 color, float thickness)
{
	auto zm1 = 1.5f * halfSize;
	auto zm3 = 3.5f * halfSize;
	// Stroke centered on the given coordinates (the default is 'inside').
	auto flags = ImDrawFlags_StrokeCenterBiased;
	drawList->AddRect(center - halfSize, center + halfSize, color, 0.0f, thickness, flags);
	drawList->AddLineH(center.x - zm3.x, center.x - zm1.x, center.y, color, thickness, flags);
	drawList->AddLineH(center.x + zm1.x, center.x + zm3.x, center.y, color, thickness, flags);
	drawList->AddLineV(center.x, center.y - zm3.y, center.y - zm1.y, color, thickness, flags);
	drawList->AddLineV(center.x, center.y + zm1.y, center.y + zm3.y, color, thickness, flags);
}

static std::string getKeyDownName(const KeyDownEvent& keyDown)
{
	auto modifiers = keyDown.getModifiers();
	return strCat(
		strCat_if(modifiers & SDL_KMOD_CTRL,  "CTRL+"),
		strCat_if(modifiers & SDL_KMOD_SHIFT, "SHIFT+"),
		strCat_if(modifiers & SDL_KMOD_ALT,   "ALT+"),
		strCat_if(modifiers & SDL_KMOD_GUI,   "GUI+"),
		SDLKey::toString(keyDown.getKeyCode()));
}

TemporaryString getShortCutForCommand(const HotKey& hotkey, std::string_view command)
{
	for (const auto& info : hotkey.getGlobalBindings()) {
		if (info.command != command) continue;
		if (const auto* keyDown = std::get_if<KeyDownEvent>(&info.event)) {
			return tmpStrCat(getKeyDownName(*keyDown));
		}
	}
	return TemporaryString{};
}

std::string getBindingName(const Event& event)
{
	if (const auto* keyDown = std::get_if<KeyDownEvent>(&event)) {
		return getKeyDownName(*keyDown);
	}
	if (const auto* button = std::get_if<MouseButtonDownEvent>(&event)) {
		switch (button->getButton()) {
			case SDL_BUTTON_LEFT:   return "left-click";
			case SDL_BUTTON_MIDDLE: return "middle-click";
			case SDL_BUTTON_RIGHT:  return "right-click";
			default: break;
		}
	}
	return toString(event);
}

[[nodiscard]] static std::string_view superName()
{
	return ImGui::GetIO().ConfigMacOSXBehaviors ? "Cmd+"sv : "Super+"sv;
}

std::string getKeyChordName(ImGuiKeyChord keyChord)
{
	auto keyCode = ImGuiKey2SDL(ImGuiKey(keyChord & ~ImGuiMod_Mask_));
	if (keyCode == SDLK_UNKNOWN) return "None";
	auto name = SDLKey::toString(keyCode);
	return strCat(
		(keyChord & ImGuiMod_Ctrl  ? "Ctrl+"sv  : ""sv),
		(keyChord & ImGuiMod_Shift ? "Shift+"sv : ""sv),
		(keyChord & ImGuiMod_Alt   ? "Alt+"sv   : ""sv),
		(keyChord & ImGuiMod_Super ? superName() : ""sv),
		name);
}

std::optional<ImGuiKeyChord> parseKeyChord(std::string_view name)
{
	if (name == "None") return ImGuiKey_None;

	// Similar to "StringOp::splitOnLast(name, '+')", but includes the last '+'
	auto [modifiers, key] = [&] -> std::pair<std::string_view, std::string_view> {
		if (auto pos = name.find_last_of('+'); pos == std::string_view::npos) {
			return {std::string_view{}, name};
		} else {
			return {name.substr(0, pos + 1), name.substr(pos + 1)};
		}
	}();

	SDL_Keycode keyCode = SDLKey::keycodeFromString(std::string(key));
	if (keyCode == SDLK_UNKNOWN) return {};

	ImGuiKeyChord keyMods =
		(modifiers.contains("Ctrl+" ) ? ImGuiMod_Ctrl  : 0) |
		(modifiers.contains("Shift+") ? ImGuiMod_Shift : 0) |
		(modifiers.contains("Alt+"  ) ? ImGuiMod_Alt   : 0) |
		(modifiers.contains(superName()) ? ImGuiMod_Super : 0);

	return SDLKey2ImGui(keyCode) | keyMods;
}

void setColors(int style)
{
	// style: 0->dark, 1->light, 2->classic, 3->colorblind
	bool light = style == 1;
	bool colorblind = style == 3;
	using enum imColor;

	//                                   AA'BB'GG'RR
	imColors[size_t(TRANSPARENT   )] = 0x00'00'00'00;
	imColors[size_t(BLACK         )] = 0xff'00'00'00;
	imColors[size_t(WHITE         )] = 0xff'ff'ff'ff;
	imColors[size_t(GRAY          )] = 0xff'80'80'80;
	imColors[size_t(YELLOW        )] = 0xff'00'ff'ff;
	imColors[size_t(RED_BG        )] = 0x40'00'00'ff;
	imColors[size_t(YELLOW_BG     )] = 0x80'00'ff'ff;

	imColors[size_t(TEXT          )] = ImGui::GetColorU32(ImGuiCol_Text);
	imColors[size_t(TEXT_DISABLED )] = ImGui::GetColorU32(ImGuiCol_TextDisabled);

	imColors[size_t(ERROR         )] = colorblind ? 0xff'00'ff'ff : 0xff'00'00'ff;
	imColors[size_t(WARNING       )] = 0xff'33'b3'ff;

	imColors[size_t(COMMENT       )] = 0xff'5c'ff'5c;
	imColors[size_t(VARIABLE      )] = 0xff'ff'ff'00;
	imColors[size_t(LITERAL       )] = light      ? 0xff'9c'5d'27 : 0xff'00'ff'ff;
	imColors[size_t(PROC          )] = colorblind ? 0xff'00'ee'aa : 0xff'cd'00'cd;

	imColors[size_t(OPERATOR      )] = 0xff'cd'cd'00;

	imColors[size_t(KEY_ACTIVE    )] = 0xff'10'40'ff;
	imColors[size_t(KEY_NOT_ACTIVE)] = 0x80'00'00'00;
}

std::string formatToString(function_ref<uint8_t(unsigned)> fetch, unsigned begin, unsigned end, std::string_view prefix,
	unsigned columns, std::string_view suffix, std::string_view separator, std::function<std::string(uint8_t)> formatFunc)
{
	std::string result;
	unsigned col = 0;
	for (unsigned addr = begin; addr <= end; ++addr) {
		if (col == 0) strAppend(result, prefix);

		auto val = fetch(addr);
		strAppend(result, formatFunc(val));

		if (++col == columns) {
			col = 0;
			strAppend(result, suffix, '\n');
		} else if (addr != end) {
			strAppend(result, separator);
		}
	}

	if (col != 0) {
		strAppend(result, suffix, '\n');
	}
	return result;
}

std::string formatToString(function_ref<uint8_t(unsigned)> fetch, unsigned begin, unsigned end, std::string_view prefix,
	unsigned columns, std::string_view suffix, std::string_view separator, std::string_view formatStr, Interpreter& interp)
{
	return formatToString(fetch, begin, end, prefix, columns, suffix, separator, [formatStr, &interp] (uint8_t val) {
		auto cmd = makeTclList("format", formatStr, val);
		auto formatted = cmd.executeCommand(interp); // may throw
		return std::string(formatted.getString());
	});
}


[[nodiscard]] std::string rawToString(
	function_ref<uint8_t(unsigned)> fetch,
	unsigned begin, unsigned end)
{
	std::string result;
	result.reserve(end - begin + 1);
	for (unsigned addr = begin; addr <= end; ++addr) {
		auto val = fetch(addr);
		result += static_cast<char>(val);
	}
	return result;
}

} // namespace openmsx
