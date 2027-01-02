#include "ImGuiPrinterViewer.hh"

#include "Connector.hh"
#include "ImGuiCpp.hh"
#include "ImGuiManager.hh"
#include "ImGuiUtils.hh"
#include "MSXMotherBoard.hh"
#include "Paper.hh"
#include "Pluggable.hh"
#include "PluggingController.hh"
#include "Printer.hh"

#include "xrange.hh"

#include <imgui.h>

#include <algorithm>
#include <cstdlib>
#include <utility>

using namespace std::literals;

namespace openmsx {

ImGuiPrinterViewer::ImGuiPrinterViewer(ImGuiManager& manager_)
	: ImGuiPart(manager_)
{
}

void ImGuiPrinterViewer::save(ImGuiTextBuffer& buf)
{
	savePersistent(buf, *this, persistentElements);
}

void ImGuiPrinterViewer::loadLine(std::string_view name, zstring_view value)
{
	loadOnePersistent(name, value, *this, persistentElements);
}

// Draw rows [first, last) of the texture in 'pixels'. Row 0 is row 'topRow' of
// the scaled down paper.
void ImGuiPrinterViewer::drawRows(const Paper* paper, int first, int last)
{
	auto width = view.size.x;
	std::fill(pixels.begin() + ptrdiff_t(first) * width,
	          pixels.begin() + ptrdiff_t(last) * width, 0xFFFFFFFF);
	if (!paper) return;

	// Average all paper-pixels in a texture-pixel, or a selection when there
	// are very many.
	auto step = std::max(1, int(view.scale) / 6);
	auto range = [&](int i, unsigned max) {
		auto b = int(float(i) * view.scale);
		auto e = std::max(b + 1, int(float(i + 1) * view.scale));
		return std::pair(std::min(b, int(max)), std::min(e, int(max)));
	};
	for (auto y : xrange(first, last)) {
		auto [y1, y2] = range(view.topRow + y, paper->getSizeY());
		if (y1 >= y2) break; // below the end of the paper
		for (auto x : xrange(width)) {
			auto [x1, x2] = range(x, paper->getSizeX());
			unsigned sum = 0;
			unsigned count = 0;
			for (int sy = y1; sy < y2; sy += step) {
				auto line = paper->getLine(unsigned(sy));
				for (int sx = x1; sx < x2; sx += step) {
					sum += line[size_t(sx)];
					++count;
				}
			}
			if (count) {
				auto gray = sum / count;
				pixels[size_t(y) * size_t(width) + size_t(x)] = 0xFF000000 | (gray * 0x010101);
			}
		}
	}
}

// Make the texture show the given part of the paper. Only draw the rows that
// changed: while printing that's typically one line of text.
void ImGuiPrinterViewer::updateTexture(ImagePrinterMSX& printer, const View& newView)
{
	auto* paper = printer.getPaper();
	auto [damageFirst, damageLast] = paper ? paper->takeDamage() : std::pair(0u, 0u);

	auto height = newView.size.y;
	auto scrolled = newView.topRow - view.topRow;
	// A new Paper can have the same address as the previous one, but then
	// it's fully damaged.
	auto reusable = texture.get() && newView.paper == view.paper &&
	                newView.size == view.size && newView.scale == view.scale &&
	                std::abs(scrolled) < height;
	view = newView;

	int first = 0;
	int last = height;
	if (reusable) {
		// 1 row extra on both sides because of rounding
		auto toRow = [&](unsigned line, int extra) {
			return std::clamp(int(float(line) / view.scale) + extra - view.topRow, 0, height);
		};
		first = height;
		last = 0;
		if (damageFirst != damageLast) {
			first = toRow(damageFirst, -1);
			last = toRow(damageLast, 2);
		}
		auto offset = ptrdiff_t(std::abs(scrolled)) * view.size.x;
		if (scrolled > 0) {
			std::copy(pixels.begin() + offset, pixels.end(), pixels.begin());
			first = std::min(first, height - scrolled);
			last = height;
		} else if (scrolled < 0) {
			std::copy_backward(pixels.begin(), pixels.end() - offset, pixels.end());
			first = 0;
			last = std::max(last, -scrolled);
		}
		if (first >= last) return; // already up to date
	} else {
		pixels.resize(size_t(view.size.x) * size_t(height));
	}
	drawRows(paper, first, last);

	if (!texture.get()) {
		texture.allocate();
		texture.setInterpolation(false);
	} else {
		texture.bind();
	}
	if (!reusable) {
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, view.size.x, height, 0, GL_RGBA,
		             GL_UNSIGNED_BYTE, pixels.data());
	} else {
		if (scrolled) { // all rows moved
			first = 0;
			last = height;
		}
		glTexSubImage2D(GL_TEXTURE_2D, 0, 0, first, view.size.x, last - first, GL_RGBA,
		                GL_UNSIGNED_BYTE, &pixels[size_t(first) * size_t(view.size.x)]);
	}
}

void ImGuiPrinterViewer::paintPaper(ImagePrinterMSX& printer)
{
	// A sheet is shown completely. A strip of fan-fold paper can be very
	// long, so fit the width and scroll vertically.
	auto paperSize = printer.getPaperSize();
	auto available = max(gl::vec2(ImGui::GetContentRegionAvail()), gl::vec2{1.0f});
	auto pixelPerInch = available.x / paperSize.x;
	if (!printer.isFanfold()) {
		pixelPerInch = std::min(pixelPerInch, available.y / paperSize.y);
	}
	auto displaySize = max(trunc(paperSize * pixelPerInch), gl::ivec2{1});
	auto head = printer.getHeadPosition() * pixelPerInch;

	// Follow the print head, but only when it moves. So it's still possible
	// to look at the other parts.
	if (head.y != lastHeadY) {
		lastHeadY = head.y;
		auto margin = 2.0f * ImGui::GetTextLineHeight();
		auto scroll = ImGui::GetScrollY();
		if (head.y < scroll || head.y + margin > scroll + available.y) {
			ImGui::SetScrollY(std::max(0.0f, head.y + margin - available.y));
		}
	}

	auto screenPos = gl::vec2(ImGui::GetCursorScreenPos());
	auto scrollY = trunc(gl::vec2{0.0f, ImGui::GetScrollY()}).y;
	auto visible = gl::ivec2{displaySize.x, std::min(displaySize.y - scrollY, int(available.y))};
	if (visible.y > 0) {
		// use the full resolution of high-DPI screens
		auto dpiScale = std::max(1.0f, ImGui::GetIO().DisplayFramebufferScale.x);
		const auto* paper = printer.getPaper();
		updateTexture(printer, View{
			.paper = paper,
			.size = trunc(gl::vec2(visible) * dpiScale),
			.scale = paper ? float(paper->getSizeX()) / (paperSize.x * pixelPerInch * dpiScale) : 1.0f,
			.topRow = int(float(scrollY) * dpiScale)});
		auto topLeft = screenPos + gl::vec2{0.0f, float(scrollY)};
		ImGui::GetWindowDrawList()->AddImage(
			texture.getImGui(), topLeft, topLeft + gl::vec2(visible));
	}
	ImGui::Dummy(gl::vec2(displaySize)); // for the scrollbar

	// Print head
	auto headPos = screenPos + head;
	auto dotHeight = pixelPerInch / 8.0f; // 9 pins
	ImGui::GetWindowDrawList()->AddRectFilled(
		headPos - gl::vec2{1.0f, 0.0f}, headPos + gl::vec2{1.0f, dotHeight}, 0xFF0000FF);
}

void ImGuiPrinterViewer::paint(MSXMotherBoard* motherBoard)
{
	if (!show) return;

	ImGui::SetNextWindowSize({480, 720}, ImGuiCond_FirstUseEver);
	im::Window("Printer viewer", &show, [&]{
		if (!motherBoard) {
			ImGui::TextUnformatted("No machine present.");
			return;
		}

		ImagePrinterMSX* msxPrinter = nullptr;
		const auto& controller = motherBoard->getPluggingController();
		for (auto* connector : controller.getConnectors()) {
			if (auto* p = dynamic_cast<ImagePrinterMSX*>(&connector->getPlugged())) {
				msxPrinter = p;
				break;
			}
		}
		if (!msxPrinter) {
			ImGui::TextUnformatted("MSX printer not plugged in.");
			return;
		}
		auto& printer = msxPrinter->getPrinter();

		const auto& style = ImGui::GetStyle();
		auto panelHeight = ImGui::GetTextLineHeight() + 2.0f * ImGui::GetFrameHeight()
		                 + 5.0f * style.ItemSpacing.y + 2.0f;
		// Not an automatic scrollbar: that changes the width, and thus the
		// height of the paper, which can make the scrollbar disappear again.
		auto scrollbar = msxPrinter->isFanfold() ? ImGuiWindowFlags_AlwaysVerticalScrollbar
		                                         : ImGuiWindowFlags_NoScrollbar;
		im::Child("##paper", {0.0f, -panelHeight}, 0, scrollbar, [&]{
			paintPaper(*msxPrinter);
		});

		ImGui::Separator();
		auto pitch = [&] {
			switch (printer.getPitch()) {
			using enum PhilipsPrinter::Pitch;
			case ELITE:        return "Elite"sv;
			case CONDENSED:    return "Condensed"sv;
			case PROPORTIONAL: return "Proportional"sv;
			default:           return "Pica"sv;
			}
		}();
		auto head = msxPrinter->getHeadPosition();
		ImGui::StrCat(pitch, printer.isLetterQuality() ? ", letter quality"sv : ""sv);
		ImGui::SameLine();
		ImGui::Text("  Paper position: %.2f inch", double(head.y));

		// No tooltips on the buttons themselves: on macOS a tooltip that sticks
		// out of this window takes the focus, that interferes with clicking.
		ImGui::Separator();
		bool onLine = msxPrinter->isOnLine();
		if (ImGui::Checkbox("On line", &onLine)) {
			msxPrinter->setOnLine(onLine);
		}
		im::Disabled(onLine, [&]{
			ImGui::SameLine();
			if (ImGui::Button("LQ")) printer.buttonLetterQuality();
			ImGui::SameLine();
			if (ImGui::Button("LF")) printer.buttonLineFeed();
			ImGui::SameLine();
			if (ImGui::Button("FF")) printer.buttonFormFeed();
		});
		ImGui::SameLine();
		if (ImGui::Button("Eject paper")) {
			msxPrinter->ejectPaper();
		}
		HelpMarker("On line: when switched off, the MSX has to wait with printing.\n"
		           "LQ: switch letter quality on or off.\n"
		           "LF: move the paper 1/6 inch.\n"
		           "FF: move the paper to the next page.\n"
		           "Eject paper: save the paper as an image and continue on new paper.\n"
		           "\n"
		           "LQ, LF and FF only work off line, like on the real printer.");

		auto selfTest = [&](const char* label, bool letterQuality) {
			if (ImGui::Button(label)) {
				printer.selfTest(letterQuality);
				msxPrinter->setOnLine(true);
			}
			ImGui::SameLine();
		};
		selfTest("Self-test", false);
		selfTest("Self-test LQ", true);
		bool hexDump = printer.isHexDump();
		if (ImGui::Checkbox("Hex dump", &hexDump)) {
			printer.setHexDump(hexDump);
			msxPrinter->setOnLine(true);
		}
		HelpMarker("Self-test: print a test page.\n"
		           "Hex dump: print all received data as hexadecimal numbers, to find "
		           "errors in programs.\n"
		           "\n"
		           "These restart the printer: it continues on a new page, with the "
		           "initial settings. On the real printer, hold LF, LQ or FF while "
		           "switching it on.");
	});
}

} // namespace openmsx
