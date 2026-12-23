#include "PhilipsPrinter.hh"

#include "PhilipsPrinterFont.hh"

#include "xrange.hh"

#include <algorithm>
#include <string_view>
#include <utility>

namespace openmsx {

static constexpr int PICA_WIDTH = PhilipsPrinter::UNITS_X / 10;
static constexpr int ELITE_WIDTH = PhilipsPrinter::UNITS_X / 12;
static constexpr int CONDENSED_WIDTH = 168; // 17.14 characters per inch
static constexpr size_t MAX_TABS = 32;
static constexpr int MIN_PRINT_WIDTH = 2 * PICA_WIDTH; // between the margins

// These always connect: they keep a fixed width in proportional mode and are
// never slanted.
[[nodiscard]] static constexpr bool isBlockGraphic(uint8_t code)
{
	return (0x10 <= code && code <= 0x1F) ||
	       (0xC0 <= code && code <= 0xD7) ||
	       (0xDB <= code && code <= 0xDF);
}

[[nodiscard]] static constexpr int densityToStep(int dotsPerInch)
{
	if (dotsPerInch <  66) return 48; //  60 dpi
	if (dotsPerInch <  76) return 40; //  72 dpi
	if (dotsPerInch <  86) return 36; //  80 dpi
	if (dotsPerInch <  96) return 32; //  90 dpi
	if (dotsPerInch < 126) return 24; // 120 dpi
	if (dotsPerInch < 146) return 21; // 137 dpi
	return 12;                        // 240 dpi
}


PhilipsPrinter::State::State()
{
	for (auto i : xrange(18)) {
		tabs.push_back(uint8_t(8 * (i + 1)));
	}
}

PhilipsPrinter::PhilipsPrinter(Output& output_)
	: output(output_)
{
}

void PhilipsPrinter::reset()
{
	line.clear();
	auto dip = output.getDipSwitches();
	topOfForm(dip.pageInches * UNITS_Y);
	s = {};
	s.pitch = dip.pitch;
	s.italic = dip.italic;
	s.slashedZero = dip.slashedZero;
	s.perforationSkip = dip.perforationSkip ? UNITS_Y : 0;
}

void PhilipsPrinter::flush()
{
	printLine();
	while (!nextSheetDots.empty()) nextSheet(false);
	output.sheetDone(getSheetLength(), false);
	s.x = s.leftMargin;
	y = 0;
	sheetTop = 0;
}

void PhilipsPrinter::buttonLetterQuality()
{
	printLine();
	s.letterQuality = !s.letterQuality;
}

void PhilipsPrinter::buttonLineFeed()
{
	feed(UNITS_Y / 6); // doesn't depend on the selected line feed
}

void PhilipsPrinter::buttonFormFeed()
{
	feed(pageLength - y);
}

void PhilipsPrinter::restart()
{
	if (y != 0 || s.x != s.leftMargin) flush(); // continue on a new page
	reset();
}

void PhilipsPrinter::selfTest(bool letterQuality)
{
	restart();
	s.pitch = Pitch::PICA;
	s.italic = false;
	s.letterQuality = letterQuality;

	for (char c : std::string_view("\x0E   NMS1431/00\x0F"
	                               "      12NC. 8622 524 31009"
	                               "           Ver. JPH011\n")) {
		write(uint8_t(c));
	}
	// Each line starts one character later. The real printer continues till
	// it's stopped, here it stops before the end of the page. So the result
	// remains visible in the printer viewer.
	static constexpr int COLUMNS = PRINT_WIDTH / PICA_WIDTH;
	for (uint8_t first = 0; pageLength - y > s.perforationSkip + s.lineFeed; ++first) {
		for (auto i : xrange(COLUMNS)) {
			auto code = uint8_t(first + i);
			if (code < 0x20) {
				write(0x01);
				code += 0x40;
			}
			write(code);
		}
		write('\n');
	}

	// Like on the real printer, letter quality remains selected.
	auto dip = output.getDipSwitches();
	s.pitch = dip.pitch;
	s.italic = dip.italic;
}

void PhilipsPrinter::setHexDump(bool enabled)
{
	restart();
	if (!enabled) return;
	s.hexDump = true;
	s.pitch = Pitch::PICA;
	s.italic = false;
}

// 16 bytes per line, separated by 2 spaces.
void PhilipsPrinter::hexByte(uint8_t data)
{
	static constexpr std::string_view digits = "0123456789ABCDEF";
	character(uint8_t(digits[data >> 4]));
	character(uint8_t(digits[data & 15]));
	if (s.x < (16 * 4 - 2) * PICA_WIDTH) {
		character(' ');
		character(' ');
	} else {
		newLine(s.lineFeed);
	}
}

void PhilipsPrinter::write(uint8_t data)
{
	if (s.hexDump) {
		hexByte(data);
		return;
	}
	if (s.imageBytes) {
		imageByte(data);
		return;
	}
	switch (s.command) {
	case NONE:
		if (data >= 0x20 || s.symbol) {
			character(data);
		} else {
			control(data);
		}
		break;
	case ESC:
		s.command = NONE;
		escape(data);
		break;
	case STYLE:
		s.command = NONE;
		style(data);
		break;
	case PAGE:
		page(data);
		break;
	default:
		parameter(data);
		break;
	}
}

void PhilipsPrinter::control(uint8_t data)
{
	switch (data) {
	case 0x01: // SOH, next byte is a special symbol
		s.symbol = true;
		break;
	case 0x08: // BS
		backspace();
		break;
	case 0x09: // HT
		tab();
		break;
	case 0x0A: // LF, includes a carriage return
	case 0x0B: // VT, same as LF
		newLine(s.lineFeed);
		break;
	case 0x0C: // FF
		printLine();
		s.x = s.leftMargin;
		feed(pageLength - y, true);
		break;
	case 0x0D: // CR
		printLine();
		s.x = s.leftMargin;
		break;
	case 0x0E: // SO
		printLine();
		s.doubleWidth = true;
		break;
	case 0x0F: // SI
		printLine();
		s.doubleWidth = false;
		break;
	case 0x18: // CAN
		line.clear();
		s.x = s.leftMargin;
		break;
	case 0x1B:
		s.command = ESC;
		break;
	default: // includes BEL
		break;
	}
}

void PhilipsPrinter::escape(uint8_t data)
{
	auto setPitch = [&](Pitch pitch) {
		printLine();
		s.pitch = pitch;
	};
	switch (data) {
	case 'N': setPitch(Pitch::PICA);         break;
	case 'E': setPitch(Pitch::ELITE);        break;
	case 'Q': setPitch(Pitch::CONDENSED);    break;
	case 'P': setPitch(Pitch::PROPORTIONAL); break;
	case '!':
		printLine();
		s.letterQuality = true;
		break;
	case '"':
		printLine();
		s.letterQuality = false;
		break;
	case 'X':
		printLine();
		s.underline = true;
		break;
	case 'Y':
		printLine();
		s.underline = false;
		break;
	case 'A':
		s.lineFeed = UNITS_Y / 6;
		break;
	case 'B':
		s.lineFeed = UNITS_Y / 9;
		break;
	case '@':
		reset();
		break;
	case '2':
		s.tabs.clear();
		break;
	case 'C': s.command = STYLE; break;
	case 'O': s.command = PAGE;  break;
	case '(':
		s.tabs.clear();
		expectDigits(SET_TABS, 3);
		break;
	case ')': expectDigits(CLEAR_TABS,    3); break;
	case 'L': expectDigits(LEFT_MARGIN,   3); break;
	case '/': expectDigits(RIGHT_MARGIN,  3); break;
	case 'T': expectDigits(FEED_144,      2); break;
	case 'Z': expectDigits(FEED_216,      2); break;
	case 'G': expectDigits(IMAGE_DENSITY, 3); break;
	case 'S': // density depends on the pitch
		s.imageStep = [&] {
			switch (s.pitch) {
			using enum Pitch;
			case ELITE:        return 30; //  96 dpi
			case CONDENSED:    return 21; // 137 dpi
			case PROPORTIONAL: return 32; //  90 dpi
			default:           return 36; //  80 dpi
			}
		}();
		expectDigits(IMAGE_LENGTH, 4);
		break;
	default:
		// Unknown codes are ignored, their parameters are printed as text.
		// These are known, but have no visible effect:
		//   '[' ']'  uni-/bi-directional printing
		//   'p' 'q'  paper-out detection on/off
		//   CR       move print head to the home position
		break;
	}
}

void PhilipsPrinter::style(uint8_t data)
{
	switch (data) {
	case 'B': printLine(); s.bold = true;          break;
	case 'b': printLine(); s.bold = false;         break;
	case 'D': printLine(); s.doubleStrike = true;  break;
	case 'd': printLine(); s.doubleStrike = false; break;
	// Script and italic can't be combined, the last one wins. When it's
	// switched off, the other becomes active again.
	case 'I':
		printLine();
		s.italic = true;
		s.scriptOverItalic = false;
		break;
	case 'i':
		if (activeItalic()) {
			printLine();
			s.italic = false;
		}
		break;
	case 'S':
	case 'U':
		printLine();
		s.script = (data == 'S') ? Script::SUPER : Script::SUB;
		s.scriptOverItalic = true;
		break;
	case 's':
		if (activeScript() == Script::SUPER) {
			printLine();
			s.script = Script::NONE;
		}
		break;
	case 'u':
		if (activeScript() == Script::SUB) {
			printLine();
			s.script = Script::NONE;
		}
		break;
	default: // ignore
		break;
	}
}

void PhilipsPrinter::page(uint8_t data)
{
	switch (data) {
	case 'I': expectDigits(PAGE_INCHES, 2); break;
	case 'S': expectDigits(PAGE_SKIP,   2); break;
	default:
		expectDigits(PAGE_LINES, 3);
		parameter(data); // already the first digit
		break;
	}
}

void PhilipsPrinter::expectDigits(State::Command command, int num)
{
	s.command = command;
	s.digitsLeft = num;
	s.value = 0;
}

void PhilipsPrinter::parameter(uint8_t data)
{
	if (s.digitsLeft == 0) {
		tabList(data);
		return;
	}
	if (data < '0' || '9' < data) {
		// invalid, ignore whole command
		if (s.command == SET_TABS) s.tabs.clear();
		s.command = NONE;
		return;
	}
	s.value = 10 * s.value + (data - '0');
	if (--s.digitsLeft == 0) execute();
}

void PhilipsPrinter::execute()
{
	auto value = s.value;
	auto command = std::exchange(s.command, NONE);
	switch (command) {
	case SET_TABS:
	case CLEAR_TABS:
		s.command = command; // executed when the separator is received
		break;
	case LEFT_MARGIN:
		if (value <= 136) setMargins(value * charWidth(), s.rightMargin);
		break;
	case RIGHT_MARGIN:
		if (value <= 136) setMargins(s.leftMargin, value * charWidth());
		break;
	case FEED_144:
		s.lineFeed = value * (UNITS_Y / 144);
		break;
	case FEED_216:
		s.lineFeed = value * (UNITS_Y / 216);
		break;
	case PAGE_LINES:
		if (value <= 220) setPageLength(value * s.lineFeed);
		break;
	case PAGE_INCHES:
		setPageLength(value * UNITS_Y);
		break;
	case PAGE_SKIP:
		if (auto skip = value * s.lineFeed; skip < pageLength) {
			s.perforationSkip = skip;
		}
		break;
	case IMAGE_DENSITY:
		s.imageStep = densityToStep(value);
		expectDigits(IMAGE_LENGTH, 4);
		break;
	case IMAGE_LENGTH:
		printLine();
		s.imageBytes = value;
		break;
	default:
		break;
	}
}

// Received a complete number in a list of tabs, plus the character behind it:
// ',' when more numbers follow, '.' at the end of the list.
void PhilipsPrinter::tabList(uint8_t separator)
{
	bool more = separator == ',';
	if (s.command == SET_TABS) {
		bool ok = more || separator == '.';
		if (s.value < 256) { // larger values are skipped
			auto previous = s.tabs.empty() ? 0 : int(s.tabs.back());
			if (s.value > previous) {
				s.tabs.push_back(uint8_t(s.value));
			} else {
				ok = false;
			}
		}
		if (more && s.tabs.size() >= MAX_TABS) ok = false;
		if (!ok) {
			// Unlike the manual says, an error clears all tabs.
			s.tabs.clear();
			more = false;
		}
	} else {
		// The firmware stops at the first position that's not a tab.
		auto it = std::ranges::find(s.tabs, s.value);
		if (it != s.tabs.end()) {
			s.tabs.erase(it);
		} else {
			more = false;
		}
	}
	if (more) {
		expectDigits(s.command, 3);
	} else {
		s.command = NONE;
	}
}

void PhilipsPrinter::setPageLength(int length)
{
	if (length == 0) return;
	topOfForm(length);
	s.perforationSkip = 0;
}

void PhilipsPrinter::setMargins(int left, int right)
{
	if (right > PRINT_WIDTH || (right - left) < MIN_PRINT_WIDTH) return;
	s.leftMargin = left;
	s.rightMargin = right;
	line.clear(); // not yet printed text is lost
	s.x = left;
}

void PhilipsPrinter::tab()
{
	printLine();
	// When there are no more tabs nothing happens.
	for (auto column : s.tabs) {
		if (auto pos = s.leftMargin + column * charWidth(); pos > s.x) {
			s.x = pos;
			break;
		}
	}
}

void PhilipsPrinter::backspace()
{
	printLine();
	s.x = std::max(s.x - charWidth(), s.leftMargin);
}

PhilipsPrinter::Script PhilipsPrinter::activeScript() const
{
	return (s.italic && !s.scriptOverItalic) ? Script::NONE : s.script;
}

bool PhilipsPrinter::activeItalic() const
{
	return s.italic && activeScript() == Script::NONE;
}

bool PhilipsPrinter::activeLetterQuality() const
{
	return s.letterQuality && s.pitch != Pitch::CONDENSED &&
	       activeScript() == Script::NONE;
}

bool PhilipsPrinter::activeBold() const
{
	return s.bold && s.pitch != Pitch::CONDENSED;
}

// Smallest horizontal step of the print head while printing text.
int PhilipsPrinter::fineStep() const
{
	return (s.pitch == Pitch::ELITE) ? 10 : 12;
}

// Without a character this returns the unit for margins, tabs and backspace,
// that's also defined in proportional mode.
int PhilipsPrinter::charWidth(std::optional<uint8_t> code) const
{
	auto width = [&] {
		switch (s.pitch) {
		case Pitch::ELITE:     return ELITE_WIDTH;
		case Pitch::CONDENSED: return CONDENSED_WIDTH;
		case Pitch::PROPORTIONAL:
			if (code && !isBlockGraphic(*code)) {
				return activeLetterQuality()
				     ? getPhilipsLetterQualityFont()[*code].width * fineStep()
				     : getPhilipsStandardFont()[*code].width * 2 * fineStep();
			}
			[[fallthrough]];
		default:
			return PICA_WIDTH;
		}
	}();
	return s.doubleWidth ? 2 * width : width;
}

void PhilipsPrinter::character(uint8_t code)
{
	if (std::exchange(s.symbol, false)) {
		if (code < 0x40 || 0x5F < code) return;
		code -= 0x40;
		if (code == 0) code = ' ';
	} else if (code == '0' && !s.slashedZero) {
		code = 0;
	}
	auto width = charWidth(code);
	if (s.x + width > s.rightMargin) newLine(s.lineFeed);
	line.emplace_back(s.x, width, code);
	s.x += width;
}

void PhilipsPrinter::imageByte(uint8_t data)
{
	auto step = s.doubleWidth ? 2 * s.imageStep : s.imageStep;
	// At 137 dpi a line is limited to 136 (instead of 137) characters.
	auto limit = (s.imageStep == 21) ? std::min(s.rightMargin, 136 * CONDENSED_WIDTH)
	                                 : s.rightMargin;
	if (s.x + step > limit) newLine(s.lineFeed);
	for (auto row : xrange(8)) {
		if (data & (1 << row)) plot(s.x, y + row * DOT_ROW);
	}
	s.x += step;
	--s.imageBytes;
}

void PhilipsPrinter::printLine()
{
	if (line.empty()) return;
	for (const auto& glyph : line) {
		printGlyph(glyph);
	}
	if (s.underline) {
		// 9th pin, fires every other step of the print head
		bool fine = activeLetterQuality() || activeBold() || s.pitch == Pitch::CONDENSED;
		auto step = (fine ? 2 : 4) * fineStep();
		for (auto x = line.front().x; x < line.back().x + line.back().width; x += step) {
			plot(x, y + 8 * DOT_ROW);
		}
	}
	line.clear();
}

void PhilipsPrinter::printGlyph(const Glyph& glyph)
{
	auto fine = fineStep();
	auto letterQuality = activeLetterQuality();
	auto bold = activeBold();
	auto script = activeScript();
	auto italic = activeItalic() && !isBlockGraphic(glyph.code);
	auto condensed = s.pitch == Pitch::CONDENSED;
	// The print head can take small steps, but standard text is printed
	// with twice the speed and half the resolution.
	auto fullResolution = letterQuality || bold || condensed;

	// Wider and bolder characters are made by repeating the same dots.
	auto column = (letterQuality || condensed) ? fine : 2 * fine;
	if (s.doubleWidth) column *= 2;
	auto wideOffset = s.doubleWidth ? column : 0;
	auto boldOffset = bold ? 2 * fine : 0;

	auto printDot = [&](int col, int row, int pass) {
		auto px = glyph.x + col * column;
		if (italic) {
			// rows shift to the right, the 9th row stays in place
			px += fullResolution ? (8 - row) * fine
			                     : (8 - row) / 2 * 2 * fine;
		}
		auto py = y + row * DOT_ROW + pass * (DOT_ROW / 2);
		plot(px, py);
		if (boldOffset) plot(px + boldOffset, py);
		if (wideOffset) plot(px + wideOffset, py);
		if (boldOffset && wideOffset) plot(px + wideOffset + boldOffset, py);
	};

	// Letter quality, superscript, subscript and double strike print the
	// line a 2nd time, after moving the paper over half a dot.
	if (letterQuality) {
		const auto& g = getPhilipsLetterQualityFont()[glyph.code];
		for (auto col : xrange(int(g.columns))) {
			auto data = g.data[size_t(col)];
			for (auto row : xrange(8)) {
				if (data & (0x8000 >> row)) printDot(col, row + g.descender, 0);
				if (data & (0x0080 >> row)) printDot(col, row + g.descender, 1);
			}
		}
		return;
	}
	const auto& g = getPhilipsStandardFont()[glyph.code];
	for (auto col : xrange(int(g.columns))) {
		for (auto bit : xrange(8)) {
			if (!(g.data[size_t(col)] & (0x80 >> bit))) continue;
			auto row = bit + g.descender;
			if (script != Script::NONE) {
				// each pass prints half of the rows
				printDot(col, row / 2 + (script == Script::SUB ? 4 : 0), row & 1);
			} else {
				printDot(col, row, 0);
				if (s.doubleStrike) printDot(col, row, 1);
			}
		}
	}
}

int PhilipsPrinter::getSheetLength() const
{
	return std::min(MAX_SHEET_LENGTH, pageLength - sheetTop);
}

void PhilipsPrinter::plot(int px, int py)
{
	py -= sheetTop;
	if (auto length = getSheetLength(); py < length) {
		output.dot(px, py);
	} else {
		nextSheetDots.emplace_back(px, py - length);
	}
}

void PhilipsPrinter::newLine(int distance)
{
	printLine();
	s.x = s.leftMargin;
	feed(distance);
	if (auto remaining = pageLength - y; remaining <= s.perforationSkip) {
		feed(remaining);
	}
}

void PhilipsPrinter::feed(int distance, bool formFeed)
{
	y += distance;
	while (y >= sheetTop + getSheetLength()) {
		nextSheet(std::exchange(formFeed, false));
	}
}

void PhilipsPrinter::nextSheet(bool formFeed)
{
	output.sheetDone(getSheetLength(), formFeed);
	sheetTop += getSheetLength();
	if (sheetTop == pageLength) {
		y -= pageLength;
		sheetTop = 0;
	}
	for (const auto& dot : std::exchange(nextSheetDots, {})) {
		plot(dot.x, dot.y + sheetTop);
	}
}

// The current position becomes the top of a new page.
void PhilipsPrinter::topOfForm(int newPageLength)
{
	// Remaining dots were relative to the end of the current sheet.
	auto offset = sheetTop + getSheetLength() - y;
	output.sheetDone(y - sheetTop, false);
	y = 0;
	sheetTop = 0;
	pageLength = newPageLength;
	for (const auto& dot : std::exchange(nextSheetDots, {})) {
		plot(dot.x, dot.y + offset);
	}
}

} // namespace openmsx
