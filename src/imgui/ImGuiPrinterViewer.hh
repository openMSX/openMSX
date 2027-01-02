#ifndef IMGUI_PRINTER_VIEWER_HH
#define IMGUI_PRINTER_VIEWER_HH

#include "ImGuiPart.hh"

#include "GLUtil.hh"
#include "gl_vec.hh"

#include <cstdint>
#include <vector>

namespace openmsx {

class ImagePrinterMSX;
class Paper;

class ImGuiPrinterViewer final : public ImGuiPart {
public:
	explicit ImGuiPrinterViewer(ImGuiManager& manager);

	[[nodiscard]] zstring_view iniName() const override {
		return "Printer viewer";
	}
	void save(ImGuiTextBuffer& buf) override;
	void loadLine(std::string_view name, zstring_view value) override;
	void paint(MSXMotherBoard* motherBoard) override;

	bool show = false;

private:
	// A part of the paper, scaled down to the size of the window.
	struct View {
		const Paper* paper = nullptr; // only used to detect changes
		gl::ivec2 size; // in texture-pixels
		float scale = 1.0f; // number of paper-pixels per texture-pixel
		int topRow = 0; // in texture-pixels
	};

	void paintPaper(ImagePrinterMSX& printer);
	void updateTexture(ImagePrinterMSX& printer, const View& newView);
	void drawRows(const Paper* paper, int first, int last);

private:
	// Contains only the visible part of the paper.
	gl::Texture texture{gl::Null{}};
	std::vector<uint32_t> pixels; // copy of 'texture'
	View view; // what's currently in 'texture'

	float lastHeadY = 0.0f;

	static constexpr auto persistentElements = std::tuple{
		PersistentElement{"show", &ImGuiPrinterViewer::show},
	};
};

} // namespace openmsx

#endif
