#ifndef PHILIPS_PRINTER_HH
#define PHILIPS_PRINTER_HH

#include <cstdint>
#include <optional>
#include <vector>

namespace openmsx {

/** Interpreter for the printer language of the Philips VW0030 and NMS 1431.
 *
 * Turns the bytes received by the printer into dots on pages. The behavior,
 * including the handling of invalid commands, follows the firmware of these
 * printers. This class doesn't know about images or files, see
 * ImagePrinterMSX for that.
 *
 * Like in the firmware, positions are integers:
 *   horizontal in units of 1/2880 inch, relative to the 8 inch print area,
 *   vertical in units of 1/432 inch, relative to the top of the page.
 */
class PhilipsPrinter
{
public:
	static constexpr int UNITS_X = 2880; // per inch
	static constexpr int UNITS_Y = 432; // per inch
	static constexpr int PRINT_WIDTH = 8 * UNITS_X;
	static constexpr int DOT_ROW = UNITS_Y / 72; // distance between 2 pins
	static constexpr int MAX_SHEET_LENGTH = 14 * UNITS_Y;

	enum class Pitch : uint8_t { PICA, ELITE, CONDENSED, PROPORTIONAL };

	/** Initial settings, selected with the DIP switches on the printer. */
	struct DipSwitches {
		int pageInches = 12;
		Pitch pitch = Pitch::PICA;
		bool italic = false;
		bool slashedZero = false;
		bool perforationSkip = false; // 1 inch
	};

	class Output {
	public:
		/** Print a dot, (x, y) is the top-left corner of its 1/72 inch cell.
		  * 'y' is always smaller than getSheetLength(). */
		virtual void dot(int x, int y) = 0;
		/** The paper moved to the next sheet.
		  * @param length Distance between the top of the finished and the
		  *               top of the next sheet. Can be shorter than
		  *               getSheetLength(), possibly even zero.
		  * @param formFeed True iff explicitly requested via a form feed. */
		virtual void sheetDone(int length, bool formFeed) = 0;
		/** Called on each reset. */
		[[nodiscard]] virtual DipSwitches getDipSwitches() const = 0;
	protected:
		~Output() = default;
	};

	explicit PhilipsPrinter(Output& output);

	void write(uint8_t data);

	/** Same as power-off followed by power-on: text that's not yet printed is
	  * lost, the current paper position becomes the top of the page. */
	void reset();

	/** Print everything that's still in the buffers and finish the page. */
	void flush();

	// Buttons on the front panel. On the real printer these only work when
	// it's off-line.
	void buttonLetterQuality();
	void buttonLineFeed();
	void buttonFormFeed();
	/** Print the received text, without moving to the next line. */
	void printPending() { printLine(); }

	// Test functions. On the real printer these are started by holding a
	// button while switching it on. So they start with a reset, on a new page.
	/** Print a page with test text. */
	void selfTest(bool letterQuality);
	/** Print all received data as hexadecimal numbers. */
	void setHexDump(bool enabled);
	[[nodiscard]] bool isHexDump() const { return s.hexDump; }

	[[nodiscard]] Pitch getPitch() const { return s.pitch; }
	[[nodiscard]] bool isLetterQuality() const { return s.letterQuality; }
	/** Position of the print head, 'y' is relative to the current sheet. */
	[[nodiscard]] int getX() const { return s.x; }
	[[nodiscard]] int getY() const { return y - sheetTop; }

	/** Length of the current sheet. Normally that's one page, but very long
	  * pages are split over multiple sheets. */
	[[nodiscard]] int getSheetLength() const;

private:
	enum class Script : uint8_t { NONE, SUPER, SUB };

	struct Dot { int x, y; };
	struct Glyph { int x, width; uint8_t code; };

	// All state that's initialized on reset.
	struct State {
		Pitch pitch = Pitch::PICA;
		Script script = Script::NONE;
		bool italic = false;
		bool scriptOverItalic = false; // which one wins if both are set
		bool letterQuality = false;
		bool bold = false;
		bool doubleStrike = false;
		bool doubleWidth = false;
		bool underline = false;
		bool slashedZero = false;

		int lineFeed = UNITS_Y / 6;
		int leftMargin = 0;
		int rightMargin = PRINT_WIDTH;
		int x = 0;
		int perforationSkip = 0;
		std::vector<uint8_t> tabs; // columns, sorted

		bool symbol = false; // previous byte was SOH

		// Command being received. For 2-letter commands this is the last letter.
		enum class Command : uint8_t {
			NONE, ESC, STYLE, PAGE, // these expect a letter
			SET_TABS, CLEAR_TABS, LEFT_MARGIN, RIGHT_MARGIN,
			FEED_144, FEED_216, PAGE_LINES, PAGE_INCHES, PAGE_SKIP,
			IMAGE_DENSITY, IMAGE_LENGTH,
		} command = Command::NONE;
		int digitsLeft = 0;
		int value = 0;

		bool hexDump = false;

		int imageBytes = 0; // remaining number of image bytes
		int imageStep = 0; // distance between image columns

		State();
	};
	using enum State::Command;

	void restart();
	void hexByte(uint8_t data);
	void control(uint8_t data);
	void escape(uint8_t data);
	void style(uint8_t data);
	void page(uint8_t data);
	void parameter(uint8_t data);
	void execute();
	void expectDigits(State::Command command, int num);

	void character(uint8_t code);
	void imageByte(uint8_t data);
	void setMargins(int left, int right);
	void tabList(uint8_t separator);
	void setPageLength(int length);
	void tab();
	void backspace();

	[[nodiscard]] Script activeScript() const;
	[[nodiscard]] bool activeItalic() const;
	[[nodiscard]] bool activeLetterQuality() const;
	[[nodiscard]] bool activeBold() const;
	[[nodiscard]] int fineStep() const;
	[[nodiscard]] int charWidth(std::optional<uint8_t> code = {}) const;

	void printLine();
	void printGlyph(const Glyph& glyph);
	void plot(int x, int y);
	void newLine(int distance);
	void feed(int distance, bool formFeed = false);
	void nextSheet(bool formFeed);
	void topOfForm(int newPageLength);

private:
	Output& output;
	State s;
	std::vector<Glyph> line; // received, but not yet printed
	std::vector<Dot> nextSheetDots; // already printed below the end of the sheet
	int y = 0; // relative to the top of the page
	int sheetTop = 0; // relative to the top of the page
	int pageLength = 12 * UNITS_Y;
};

} // namespace openmsx

#endif
