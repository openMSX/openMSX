/** \file Printer.hh
 * Dot Matrix Printer Emulation
 *   code mostly copied from blueMSX
 *   but changed to:
 *      OO-style
 *      save to png images (with anti-aliased circles)
 *      fit in openMSX structure
 */

#ifndef PRINTER_HH
#define PRINTER_HH

#include "PhilipsPrinter.hh"
#include "PrinterCore.hh"

#include "Observer.hh"
#include "gl_vec.hh"

#include "BooleanSetting.hh"
#include "EnumSetting.hh"

#include <array>
#include <memory>
#include <utility>

namespace openmsx {

class MSXMotherBoard;
class IntegerSetting;
class Paper;

// Abstract image printer
class ImagePrinter : public PrinterCore
{
public:
	void write(uint8_t data) override;
	void forceFormFeed() override;

protected:
	explicit ImagePrinter(MSXMotherBoard& motherBoard);
	~ImagePrinter() override;

	void resetEmulatedPrinter();
	void printGraphicByte(uint8_t data);
	void seekPrinterHeadRelative(double offset);
	void ensurePrintPage();
	void flushEmulatedPrinter();
	void printVisibleCharacter(uint8_t data);
	void plot9Dots(double x, double y, unsigned pattern);

	[[nodiscard]] virtual std::pair<unsigned, unsigned> getNumberOfDots() = 0;
	virtual void resetSettings() = 0;
	[[nodiscard]] virtual unsigned calcEscSequenceLength(uint8_t character) = 0;
	virtual void processEscSequence() = 0;
	virtual void processCharacter(uint8_t data) = 0;

protected:
	static constexpr unsigned PIXEL_WIDTH = 8;

	double graphDensity;
	double fontDensity;
	double hpos;
	double vpos;
	double pageTop;
	double lineFeed;
	double pageHeight;
	double printAreaTop = -1.0;
	double printAreaBottom = 0.0;
	double pixelSizeX;
	double pixelSizeY;
	int  eightBit = 0;
	unsigned leftBorder;
	unsigned rightBorder;
	unsigned fontWidth;
	unsigned remainingCommandBytes = 0;
	unsigned sizeEscPos = 0;
	unsigned sizeRemainingDataBytes = 0;
	unsigned ramLoadOffset = 0;
	unsigned ramLoadEnd = 0;
	unsigned lines;
	enum class CountryCode : uint8_t {
		USA              = 0,
		FRANCE           = 1,
		GERMANY          = 2,
		UNITED_KINGDOM   = 3,
		DENMARK          = 4,
		SWEDEN           = 5,
		ITALY            = 6,
		SPAIN            = 7,
		JAPAN            = 8
	};
	CountryCode countryCode = CountryCode::USA;

	static constexpr int MAX_ESC_CMDSIZE = 8;
	std::array<uint8_t, MAX_ESC_CMDSIZE> abEscSeq;

	static constexpr int MAX_FONT_WIDTH = 12;
	struct FontInfo {
		std::array<uint8_t, 256 * MAX_FONT_WIDTH> rom;
		std::array<uint8_t, 256 * MAX_FONT_WIDTH> ram;
		double pixelDelta;
		unsigned charWidth;
		bool useRam;
	} fontInfo;

	bool bold = false;
	bool proportional = false;
	bool italic = false;
	bool superscript = false;
	bool subscript = false;
	bool doubleWidth = false;
	bool underline = false;
	bool doubleStrike = false;
	bool escSequence = false;
	bool alternateChar = false;
	bool detectPaperOut = false;
	bool normalAfterLine = false;
	bool ninePinGraphics = false;
	bool leftToRight = false;
	bool elite = false;
	bool compressed = false;
	bool noHighEscapeCodes = false;

private:
	MSXMotherBoard& motherBoard;
	std::unique_ptr<Paper> paper;

	std::shared_ptr<IntegerSetting> dpiSetting;
};

// Emulated MSX printer: Philips VW0030 / NMS 1431
class ImagePrinterMSX final : public PrinterCore, private PhilipsPrinter::Output
                            , private Observer<Setting>
{
public:
	enum class PaperType : uint8_t { SHEET, FANFOLD };

	explicit ImagePrinterMSX(MSXMotherBoard& motherBoard);
	ImagePrinterMSX(const ImagePrinterMSX&) = delete;
	ImagePrinterMSX(ImagePrinterMSX&&) = delete;
	ImagePrinterMSX& operator=(const ImagePrinterMSX&) = delete;
	ImagePrinterMSX& operator=(ImagePrinterMSX&&) = delete;
	~ImagePrinterMSX() override;

	// Pluggable
	[[nodiscard]] zstring_view getName() const override;
	[[nodiscard]] zstring_view getDescription() const override;
	void plugHelper(Connector& connector, EmuTime time) override;

	[[nodiscard]] double getPaperWidth() const; // in inches

	// PrinterPortDevice
	[[nodiscard]] bool getStatus(EmuTime time) override;

	// Front panel (for ImGui)
	[[nodiscard]] bool isOnLine() const { return onLine; }
	void setOnLine(bool newOnLine);
	void ejectPaper() { forceFormFeed(); }
	[[nodiscard]] PhilipsPrinter& getPrinter() { return printer; }

	// Preview (for ImGui)
	[[nodiscard]] bool isFanfold() const;
	/** Returns nullptr when nothing is printed yet. */
	[[nodiscard]] Paper* getPaper() { return paper.get(); }
	/** Size of the paper, including the current page, in inches. */
	[[nodiscard]] gl::vec2 getPaperSize() const;
	/** Position of the print head on the paper, in inches. */
	[[nodiscard]] gl::vec2 getHeadPosition() const;

	// Access to settings (for ImGui)
	[[nodiscard]] IntegerSetting& getResolutionSetting() { return *dpiSetting; }
	[[nodiscard]] EnumSetting<PaperType>& getPaperTypeSetting() { return paperTypeSetting; }
	[[nodiscard]] EnumSetting<int>& getPageLengthSetting() { return pageLengthSetting; }
	[[nodiscard]] EnumSetting<PhilipsPrinter::Pitch>& getPitchSetting() { return pitchSetting; }
	[[nodiscard]] BooleanSetting& getItalicSetting() { return italicSetting; }
	[[nodiscard]] BooleanSetting& getSlashedZeroSetting() { return slashedZeroSetting; }
	[[nodiscard]] BooleanSetting& getPerforationSkipSetting() { return perforationSkipSetting; }

	template<typename Archive>
	void serialize(Archive& ar, unsigned version);

private:
	// PrinterCore
	void write(uint8_t data) override;
	void forceFormFeed() override;

	// PhilipsPrinter::Output
	void dot(int x, int y) override;
	void sheetDone(int length, bool formFeed) override;
	[[nodiscard]] PhilipsPrinter::DipSwitches getDipSwitches() const override;

	// Observer<Setting>
	void update(const Setting& setting) noexcept override;

	void ensurePaper(int length);
	void savePaper();

private:
	MSXMotherBoard& motherBoard;
	std::shared_ptr<IntegerSetting> dpiSetting;
	EnumSetting<PaperType> paperTypeSetting;
	EnumSetting<int> pageLengthSetting;
	EnumSetting<PhilipsPrinter::Pitch> pitchSetting;
	BooleanSetting italicSetting;
	BooleanSetting slashedZeroSetting;
	BooleanSetting perforationSkipSetting;
	std::unique_ptr<Paper> paper;
	double dpi = 0.0; // resolution of the current 'paper'
	double leftMargin = 0.0; // of the current 'paper', in inches
	int sheetStart = 0; // position of the current sheet on 'paper'
	bool onLine = true;
	PhilipsPrinter printer;
};

// emulated Epson printer
class ImagePrinterEpson final : public ImagePrinter
{
public:
	explicit ImagePrinterEpson(MSXMotherBoard& motherBoard);

	// Pluggable
	[[nodiscard]] zstring_view getName() const override;
	[[nodiscard]] zstring_view getDescription() const override;

	template<typename Archive>
	void serialize(Archive& ar, unsigned version);

private:
	[[nodiscard]] unsigned parseNumber(unsigned sizeStart, unsigned sizeChars);

	[[nodiscard]] std::pair<unsigned, unsigned> getNumberOfDots() override;
	void resetSettings() override;
	[[nodiscard]] unsigned calcEscSequenceLength(uint8_t character) override;
	void processEscSequence() override;
	void processCharacter(uint8_t data) override;
};

} // namespace openmsx

#endif
