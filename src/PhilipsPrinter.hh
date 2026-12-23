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

	class Output {
	public:
		/** Print a dot, (x, y) is the top-left corner of its 1/72 inch cell.
		  * 'y' is always smaller than the page length. */
		virtual void dot(int x, int y) = 0;
		/** The paper moved to the next page.
		  * @param formFeed True iff explicitly requested via a form feed. */
		virtual void pageDone(bool formFeed) = 0;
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

	[[nodiscard]] int getPageLength() const { return pageLength; }

private:
	enum class Pitch : uint8_t { PICA, ELITE, CONDENSED, PROPORTIONAL };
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

		int lineFeed = UNITS_Y / 6;
		int leftMargin = 0;
		int rightMargin = PRINT_WIDTH;
		int x = 0;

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

		int imageBytes = 0; // remaining number of image bytes
		int imageStep = 0; // distance between image columns
	};
	using enum State::Command;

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
	void nextPage(bool formFeed);

private:
	Output& output;
	State s;
	std::vector<Glyph> line; // received, but not yet printed
	std::vector<Dot> nextPageDots; // already printed below the end of the page
	int y = 0;
	int pageLength = 12 * UNITS_Y;
};

} // namespace openmsx

#endif
