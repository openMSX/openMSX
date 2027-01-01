// SPDX-License-Identifier: GPL-2.0-or-later
#include "ImGuiVDPUtils.hh"

#include "ImGuiUtils.hh"

#include "GLUtil.hh"

#include "narrow.hh"
#include "ranges.hh"
#include "xrange.hh"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <ranges>
#include <string_view>

namespace openmsx {

void overridableSettings(std::string_view title, std::string_view widestValue, bool& overrideAll,
                         std::initializer_list<OverridableSetting> settings,
                         std::string_view help)
{
	auto isOverridden = [&](const OverridableSetting& s) { return s.overridden && (overrideAll || *s.overridden); };
	auto skipRow = [] { ImGui::Dummy({0.0f, ImGui::GetFrameHeight()}); };
	im::Group([&]{
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted(title);
		if (!widestValue.empty()) {
			auto pos = ImGui::GetCursorPos();
			ImGui::Dummy(ImGui::CalcTextSize(widestValue));
			ImGui::SetCursorPos(pos);
		}
		for (const auto& s : settings) {
			im::Disabled(isOverridden(s) || !s.vdpValueUsed, [&]{
				ImGui::AlignTextToFramePadding(); // align with the widgets next to it
				ImGui::TextUnformatted(s.vdpValue);
			});
		}
	});
	ImGui::SameLine();
	im::Group([&]{
		ImGui::Checkbox("Manual override", &overrideAll);
		if (!help.empty()) HelpMarker(help);
		im::Group([&]{
			im::Disabled(overrideAll, [&]{
				for (const auto& s : settings) {
					if (!s.overridden) { skipRow(); continue; }
					// while 'overrideAll' is set, show (and toggle) 'overrideAll' instead
					im::ID(s.overridden, [&]{
						ImGui::Checkbox("##override", overrideAll ? &overrideAll : s.overridden);
					});
				}
			});
		});
		ImGui::SameLine();
		im::Group([&]{
			im::ItemWidth(ImGui::GetFontSize() * 9.0f, [&]{
				for (const auto& s : settings) {
					if (!s.overridden) { skipRow(); continue; }
					im::Disabled(!isOverridden(s), s.editor);
				}
			});
		});
	});
}

void zoomAndGridSettings(int& zoom, bool& grid, gl::vec4& gridColor)
{
	ImGui::SetNextItemWidth(ImGui::GetFontSize() * 3.0f);
	ImGui::Combo("Zoom", &zoom, "1x\0002x\0003x\0004x\0005x\0006x\0007x\0008x\000");
	ImGui::Checkbox("grid", &grid);
	ImGui::SameLine();
	im::Disabled(!grid, [&]{
		ImGui::ColorEdit4("Grid color", gridColor.data(),
			ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel | ImGuiColorEditFlags_AlphaBar);
	});
}

void rasterBeamSettings(bool& rasterBeam, gl::vec4& color, gl::ivec2 pos, ImFont* font, std::string_view help)
{
	ImGui::Checkbox("beam", &rasterBeam);
	ImGui::SameLine();
	im::Disabled(!rasterBeam, [&]{
		ImGui::ColorEdit4("raster beam color", color.data(),
			ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel | ImGuiColorEditFlags_AlphaBar);
		ImGui::SameLine();
		im::Font(font, [&]{
			ImGui::StrCat('(', dec_string<4>(pos.x), ',', dec_string<4>(pos.y), ')');
		});
	});
	HelpMarker(help);
}

void addRasterBeam(ImDrawList* drawList, gl::vec2 scrnPos, gl::vec2 zoom, gl::vec2 pos, gl::vec4 color)
{
	auto center = scrnPos + (pos + gl::vec2{0.5f}) * zoom;
	addCrosshair(drawList, center, zoom, ImGui::ColorConvertFloat4ToU32(color), zoom.y * 0.5f);
}

std::string formatVramData(function_ref<uint8_t(unsigned)> read, unsigned address, unsigned count)
{
	std::string result;
	for (auto i : xrange(count)) {
		strAppend(result, hex_string<2, HexCase::upper>(read(address + i)), '\n');
	}
	return result;
}

void checkerBoardSettings(std::string_view toolTip, gl::vec4& color1, gl::vec4& color2, int& size)
{
	ImGui::TextUnformatted("Checkerboard:"sv);
	simpleToolTip(toolTip);
	ImGui::SameLine();
	colorEditWithReset("checkerboard color1", color1, defaultCheckerBoardColor1);
	ImGui::SameLine();
	colorEditWithReset("checkerboard color2", color2, defaultCheckerBoardColor2);
	im::Indent([&]{
		ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6.0f);
		if (ImGui::InputInt("size", &size)) {
			size = std::clamp(size, 0, maxCheckerBoardSize);
		}
		simpleToolTip("0 = no checkerboard");
	});
}

void comboFgBgColor(int& colorValue)
{
	int fg = (colorValue >> 4) & 0x0f;
	int bg = (colorValue >> 0) & 0x0f;
	ImGui::SetNextItemWidth(ImGui::GetFontSize() * 3.0f);
	if (ImGui::Combo("fg", &fg, colorItems)) {
		colorValue = (fg << 4) | bg;
	}
	ImGui::SetNextItemWidth(ImGui::GetFontSize() * 3.0f);
	ImGui::SameLine();
	if (ImGui::Combo("bg", &bg, colorItems)) {
		colorValue = (fg << 4) | bg;
	}
}

gl::Texture createHexDigitsTexture()
{
	// font definition: 16 glyphs 0-9 A-F, each 5 x 8 pixels
	static constexpr int charWidth = 5;
	static constexpr int charHeight = 8;
	static constexpr int totalWidth = 16 * charWidth;
	static constexpr int totalSize = totalWidth * charHeight;
	static constexpr std::string_view glyphs =
		" ...  ...  ................................................  ........ .........."
		".MMM...M. .MMM..MMM..M.M..MMM..MMM..MMM..MMM..MMM..MMM..MM....MM..MM...MMM..MMM."
		".M.M..MM. ...M....M..M.M..M....M......M..M.M..M.M..M.M..M.M..M....M.M..M....M..."
		".M.M...M.  .MM..MMM..M.M..MMM..MMM.  .M..MMM..MMM..MMM..MM...M.  .M.M..MMM..MMM."
		".M.M. .M. .M.. ...M..MMM....M..M.M.  .M..M.M....M..M.M..M.M..M.  .M.M..M....M..."
		".M.M. .M. .M......M....M....M..M.M.  .M..M.M....M..M.M..M.M..M....M.M..M....M.  "
		".MMM. .M. .MMM..MMM.  .M..MMM..MMM.  .M..MMM..MMM..M.M..MM....MM..MM...MMM..M.  "
		" ...  ... ..........  .............  ......................  ........ ........  ";
	static_assert(glyphs.size() == totalSize);
	static_assert(hexDigitSize.x == charWidth && hexDigitSize.y == charHeight);

	// transform to 32-bit RGBA
	std::array<uint32_t, totalSize> pixels;
	for (auto [c, p] : std::views::zip(glyphs, pixels)) {
		p = (c == ' ') ? ImColor(0.0f, 0.0f, 0.0f, 0.0f)  // transparent
		  : (c == '.') ? ImColor(0.0f, 0.0f, 0.0f, 0.7f)  // black semi-transparent outline
		               : ImColor(1.0f, 1.0f, 1.0f, 0.7f); // white semi-transparent
	}

	// and upload as a texture
	gl::Texture tex(gl::Null{});
	tex.upload({totalWidth, charHeight}, pixels);
	return tex;
}

void addHexDigits(ImDrawList* drawList, gl::vec2 pos, gl::vec2 step, unsigned value, int numDigits)
{
	static constexpr float texDigitWidth = 1.0f / 16.0f;
	static constexpr gl::vec2 texDigitSize{texDigitWidth, 1.0f};
	for (auto i : xrange(numDigits)) {
		auto digit = (value >> (4 * (numDigits - 1 - i))) & 15;
		gl::vec2 uv{narrow_cast<float>(digit) * texDigitWidth, 0.0f};
		drawList->PrimRectUV(pos, pos + hexDigitSize, uv, uv + texDigitSize, 0xffffffff);
		pos += step;
	}
}

void addTiles(ImDrawList* drawList, const gl::Texture& tex, gl::vec2 pos, gl::vec2 cellSize, gl::ivec2 numCells,
              function_ref<std::pair<gl::vec2, gl::vec2>(int column, int row)> uv)
{
	auto num = numCells.x * numCells.y;
	im::ScopedTextureParams texParams(drawList); // nearest
	drawList->PushTexture(tex.getImGui());
	drawList->PrimReserve(6 * num, 4 * num);
	for (auto row : xrange(numCells.y)) {
		for (auto column : xrange(numCells.x)) {
			gl::vec2 p1 = pos + cellSize * gl::vec2{float(column), float(row)};
			auto [uv1, uv2] = uv(column, row);
			drawList->PrimRectUV(p1, p1 + cellSize, uv1, uv2, 0xffffffff);
		}
	}
	drawList->PopTexture();
}

void addHexNumbers(ImDrawList* drawList, const gl::Texture& hexDigits, gl::vec2 pos, gl::vec2 cellSize,
                   gl::ivec2 numCells, gl::vec2 step, int numDigits, function_ref<unsigned(int column, int row)> number)
{
	auto num = numCells.x * numCells.y * numDigits;
	im::ScopedTextureParams texParams(drawList); // nearest
	drawList->PushTexture(hexDigits.getImGui());
	drawList->PrimReserve(6 * num, 4 * num);
	for (auto row : xrange(numCells.y)) {
		for (auto column : xrange(numCells.x)) {
			gl::vec2 p = pos + cellSize * gl::vec2{float(column), float(row)};
			addHexDigits(drawList, p, step, number(column, row), numDigits);
		}
	}
	drawList->PopTexture();
}

bool copyPatternDataPopup(bool hasColorData, function_ref<std::string()> patternData,
                          function_ref<std::string()> colorData)
{
	const char* caption = hasColorData
		? "Copy pattern and color data to clipboard"
		: "Copy pattern data to clipboard";
	return copyToClipboardPopup("PatternCopyPopup", caption, [&]{
		auto text = strCat("Pattern data\n", patternData());
		if (hasColorData) {
			strAppend(text, "Color data\n", colorData());
		}
		return text;
	});
}

void printPatternNr(unsigned pattern)
{
	ImGui::StrCat("Pattern: ", pattern, " (0x", hex_string<3>(pattern), ')');
}

void printAddress(std::string_view name, unsigned address, int digits)
{
	ImGui::StrCat(name, " address:");
	ImGui::StrCat("  0x", hex_string(Digits{size_t(digits)}, address));
}

void printAddressRange(std::string_view name, unsigned address, unsigned count, int digits)
{
	Digits d{size_t(digits)};
	ImGui::StrCat(name, " address:");
	ImGui::StrCat("  0x", hex_string(d, address), "-0x", hex_string(d, address + count - 1));
}

void renderTextPatterns(function_ref<uint8_t(unsigned)> pat, uint32_t fg, uint32_t bg,
                        std::span<uint32_t> output)
{
	for (auto row : xrange(8)) {
		for (auto column : xrange(32)) {
			auto patNum = 32 * row + column;
			auto offset = 8 * patNum;
			for (auto y : xrange(8)) {
				auto out = subspan<6>(output, (8 * row + y) * 192 + 6 * column);
				drawPatternRow6(pat(offset + y), fg, bg, out);
			}
		}
	}
}

void renderGraphic1Patterns(function_ref<uint8_t(unsigned)> pat, function_ref<uint8_t(unsigned)> col,
                            std::span<const uint32_t, 16> palette, std::span<uint32_t> output)
{
	for (auto row : xrange(8)) {
		for (auto group : xrange(4)) { // 32 columns, split in 4 groups of 8
			auto color = col(4 * row + group);
			auto fg = palette[color >> 4];
			auto bg = palette[color & 15];
			for (auto subColumn : xrange(8)) {
				auto column = 8 * group + subColumn;
				auto patNum = 32 * row + column;
				auto offset = 8 * patNum;
				for (auto y : xrange(8)) {
					auto out = subspan<8>(output, (8 * row + y) * 256 + 8 * column);
					drawPatternRow8(pat(offset + y), fg, bg, out);
				}
			}
		}
	}
}

void renderGraphic2Patterns(function_ref<uint8_t(unsigned)> pat, function_ref<uint8_t(unsigned)> col,
                            std::span<const uint32_t, 16> palette, int banks, std::span<uint32_t> output)
{
	for (auto row : xrange(banks * 8)) {
		for (auto column : xrange(32)) {
			auto patNum = 32 * row + column;
			auto offset = 8 * patNum;
			for (auto y : xrange(8)) {
				auto color = col(offset + y);
				auto fg = palette[color >> 4];
				auto bg = palette[color & 15];
				auto out = subspan<8>(output, (8 * row + y) * 256 + 8 * column);
				drawPatternRow8(pat(offset + y), fg, bg, out);
			}
		}
	}
}

void renderMulticolorPatterns(function_ref<uint8_t(unsigned)> pat,
                              std::span<const uint32_t, 16> palette, std::span<uint32_t> output)
{
	for (auto group : xrange(4)) {
		for (auto row : xrange(8)) {
			for (auto column : xrange(32)) {
				auto patNum = 32 * row + column;
				auto offset = 8 * patNum + 2 * group;
				for (auto y : xrange(2)) {
					auto out = subspan<2>(output, (16 * group + 2 * row + y) * 64 + 2 * column);
					auto pattern = pat(offset + y);
					out[0] = palette[pattern >> 4];
					out[1] = palette[pattern & 15];
				}
			}
		}
	}
}

void renderSpritePatterns8(function_ref<uint8_t(unsigned)> pat, std::span<uint32_t> output)
{
	auto zero = getColor(imColor::TRANSPARENT);
	auto one  = getColor(imColor::TEXT);
	for (auto row : xrange(8)) {
		for (auto column : xrange(32)) {
			auto patNum = 32 * row + column;
			auto offset = 8 * patNum;
			for (auto y : xrange(8)) {
				auto pattern = pat(offset + y);
				auto out = subspan<8>(output, (8 * row + y) * 256 + 8 * column);
				drawPatternRow8(pattern, one, zero, out);
			}
		}
	}
}

void renderSpritePatterns16(function_ref<uint8_t(unsigned)> pat, std::span<uint32_t> output)
{
	auto zero = getColor(imColor::TRANSPARENT);
	auto one  = getColor(imColor::TEXT);
	for (auto row : xrange(4)) {
		for (auto column : xrange(16)) {
			auto patNum = 4 * (16 * row + column);
			auto offset = 8 * patNum;
			for (auto y : xrange(16)) {
				auto patternA = pat(offset + y +  0);
				auto patternB = pat(offset + y + 16);
				auto outA = subspan<8>(output, (16 * row + y) * 256 + 16 * column +  0);
				auto outB = subspan<8>(output, (16 * row + y) * 256 + 16 * column +  8);
				drawPatternRow8(patternA, one, zero, outA);
				drawPatternRow8(patternB, one, zero, outB);
			}
		}
	}
}

std::pair<gl::vec2, gl::vec2> spritePatternUV(unsigned pattern, int size)
{
	auto cells = spritePatternCells(size);
	auto cell = (size == 16) ? (pattern / 4) : pattern;
	auto perRow = unsigned(cells.x);
	auto recipCells = recip(cells);
	gl::vec2 uv1 = gl::vec2{float(cell % perRow), float(cell / perRow)} * recipCells;
	return {uv1, uv1 + recipCells};
}

bool clipSpriteBoxSide(int& pos, int& size, int limit)
{
	if (pos < 0) {
		size += pos;
		pos = 0;
	} else if (pos + size > limit) {
		size = limit - pos;
	}
	return size > 0;
}

void spriteBoxSettings(bool& draw, gl::vec4& color, int& onAll)
{
	ImGui::Checkbox("Bounding box", &draw);
	im::Indent([&]{
		im::Disabled(!draw, [&]{
			ImGui::ColorEdit4("color", color.data(),
				ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_AlphaBar);
			ImGui::RadioButton("On hovered sprites", &onAll, 0);
			ImGui::RadioButton("On all sprites", &onAll, 1);
		});
	});
}

void drawSpriteBoxes(ImDrawList* drawList, gl::vec2 scrnPos, gl::vec2 zoom, std::span<const SpriteBox> boxes,
                     gl::vec4 color, bool onAll, bool hovered, gl::ivec2 hoverPos)
{
	auto boxColor = ImGui::ColorConvertFloat4ToU32(color);
	for (const auto& b : boxes) {
		if (onAll || (hovered && b.contains(hoverPos))) {
			gl::vec2 tl = scrnPos + gl::vec2{float(b.x), float(b.y)} * zoom;
			gl::vec2 br = tl + gl::vec2{float(b.w), float(b.h)} * zoom;
			drawList->AddRect(tl, br, boxColor);
		}
	}
}

void printSpriteBoxes(std::span<const SpriteBox> boxes, gl::ivec2 pos, int patternDigits)
{
	for (const auto& b : boxes) {
		if (!b.contains(pos)) continue;
		ImGui::Bullet();
		ImGui::StrCat("sprite ", b.sprite, ": pat=", b.pattern, " (0x", hex_string(Digits{size_t(patternDigits)}, b.pattern), ")\n"
		              "x,y=", b.vramX, ',', b.vramY, " (0x", hex_string<2>(b.vramX), ",0x", hex_string<2>(b.vramY), ')');
	}
}

// Fixed (not depending on the counts) horizontal position, as a fraction of the
// histogram width: linear up to 'limit' (at 1/2), then a power curve that ends
// at 1 for 'maxSprites', with the same slope at 'limit' so there's no kink.
static float spritesPerLineX(int n, int limit, int maxSprites)
{
	if (n <= limit) return 0.5f * float(n) / float(limit);
	float p = float(maxSprites - limit) / float(limit); // slope match at 'limit'
	float t = float(std::min(n, maxSprites) - limit) / float(maxSprites - limit);
	return 1.0f - 0.5f * std::pow(1.0f - t, p);
}

void spritesPerLineHistogram(bool show, std::span<const uint8_t> counts, int limit, int maxSprites, float zoom)
{
	if (!show) return;
	assert(!counts.empty());
	assert(maxSprites >= 2 * limit); // keeps the curve above 'limit' concave
	assert(spritesPerLineX(limit, limit, maxSprites) == 0.5f);
	assert(spritesPerLineX(maxSprites, limit, maxSprites) == 1.0f);
	float width = 5.0f * ImGui::GetFontSize();
	gl::vec2 size{width, zoom * float(counts.size())};
	gl::vec2 pos = ImGui::GetCursorScreenPos();
	ImGui::InvisibleButton("##spritesPerLine", size);

	auto* drawList = ImGui::GetWindowDrawList();
	drawList->AddRectFilled(pos, pos + size, ImGui::GetColorU32(ImGuiCol_FrameBg));
	auto normalCol = ImGui::GetColorU32(ImGuiCol_PlotHistogram);
	auto overCol = getColor(imColor::ERROR);
	// one rectangle per run of lines with the same count, nothing for 0
	for (size_t y = 0; y < counts.size(); /**/) {
		auto n = counts[y];
		auto end = y + 1;
		while ((end < counts.size()) && (counts[end] == n)) ++end;
		if (n) {
			drawList->AddRectFilled(pos + gl::vec2{0.0f, zoom * float(y)},
			                        pos + gl::vec2{width * spritesPerLineX(n, limit, maxSprites), zoom * float(end)},
			                        (n > limit) ? overCol : normalCol);
		}
		y = end;
	}
	float limitX = pos.x + 0.5f * width;
	drawList->AddLineV(limitX, pos.y, pos.y + size.y, ImGui::GetColorU32(ImGuiCol_Text, 0.5f));

	if (ImGui::IsItemHovered()) {
		auto line = int((ImGui::GetMousePos().y - pos.y) / zoom);
		if ((0 <= line) && (line < int(counts.size()))) {
			int n = counts[line];
			im::Tooltip([&]{ ImGui::StrCat(n, " sprite", (n == 1 ? "" : "s"), " on line ", line); });
		}
	}
	ImGui::SameLine();
}

void spritesPerLineSettings(bool& show, std::span<const uint8_t> counts, int limit,
                            std::string_view extraHelp)
{
	ImGui::Checkbox("Sprites per line", &show);
	HelpMarker(tmpStrCat("The number of sprites on each display line. On lines with more than ", limit,
	                     " sprites the higher sprite numbers are not drawn.", extraHelp));
	if (!show) return;
	assert(!counts.empty());
	im::Indent([&]{
		auto busiest = std::ranges::max_element(counts);
		auto overLimit = std::ranges::count_if(counts, [&](uint8_t n) { return n > limit; });
		ImGui::StrCat("max: ", int(*busiest), " sprite", (*busiest == 1 ? "" : "s"),
		              ", on line ", busiest - counts.begin());
		ImGui::StrCat(overLimit, " line", (overLimit == 1 ? "" : "s"), " over the limit");
	});
}

} // namespace openmsx
