#include "catch.hpp"
#include "PhilipsPrinter.hh"

#include <algorithm>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace openmsx;
using namespace std::literals;

namespace {

using Dots = std::set<std::pair<int, int>>;

struct TestPrinter final : PhilipsPrinter::Output
{
	void dot(int x, int y) override {
		CHECK(y >= 0);
		CHECK(y < printer.getSheetLength());
		pages.back().emplace(x, y);
		strip.emplace(x, sheetStart + y);
	}
	void sheetDone(int length, bool formFeed) override {
		CHECK(length >= 0);
		CHECK(length <= printer.getSheetLength());
		sheetStart += length;
		if (formFeed) ++formFeeds;
		pages.emplace_back();
	}

	PhilipsPrinter::DipSwitches getDipSwitches() const override {
		return dip;
	}

	void send(std::string_view str) {
		for (char c : str) printer.write(uint8_t(c));
	}
	// Returns the current position, by printing a single dot there.
	// At the right margin that dot already goes to the next line.
	std::pair<int, int> mark() {
		send("\033Y"); // prints the text before it
		auto page = pages.size();
		auto before = pages.back();
		send("\033G2400001\001"sv);
		REQUIRE(pages.size() == page);
		for (const auto& d : pages.back()) {
			if (!before.contains(d)) return d;
		}
		FAIL("no new dot");
		return {};
	}
	[[nodiscard]] const Dots& page() const { return pages.back(); }

	std::vector<Dots> pages{1};
	Dots strip; // all pages below each other
	int sheetStart = 0;
	int formFeeds = 0;
	PhilipsPrinter::DipSwitches dip;
	PhilipsPrinter printer{*this};
};

// Position after sending the given string.
std::pair<int, int> posAfter(std::string_view str)
{
	TestPrinter p;
	p.send(str);
	return p.mark();
}

Dots dotsOf(std::string_view str)
{
	TestPrinter p;
	p.send(str);
	p.send("\r");
	return p.page();
}

Dots shifted(const Dots& in, int dx, int dy)
{
	Dots result;
	for (auto [x, y] : in) result.emplace(x + dx, y + dy);
	return result;
}

Dots merged(Dots a, const Dots& b)
{
	a.insert(b.begin(), b.end());
	return a;
}

} // namespace

TEST_CASE("PhilipsPrinter: horizontal position")
{
	// pitch
	CHECK(posAfter("AB").first           == 2 * 288);
	CHECK(posAfter("\033EAB").first      == 2 * 240);
	CHECK(posAfter("\033QAB").first      == 2 * 168);
	CHECK(posAfter("\033Q\033NAB").first == 2 * 288);
	CHECK(posAfter("\016A\017A").first   == 3 * 288); // SO SI
	// proportional: narrow and wide characters, block graphics keep their width
	CHECK(posAfter("\033Pi").first < posAfter("\033Pm").first);
	CHECK(posAfter("\033P\xDB").first == 288);
	CHECK(posAfter("\033Pi").first == 9 * 24);
	CHECK(posAfter("\033P\033!i").first == 20 * 12);
	// backspace, never past the left margin
	CHECK(posAfter("A \010").first == 288);
	CHECK(posAfter("A\010\010\010").first == 0);
	// default tabs, relative to the left margin in the current pitch
	CHECK(posAfter("\t").first == 8 * 288);
	CHECK(posAfter("12345678\t").first == 16 * 288);
	CHECK(posAfter("\033E1\t").first == 8 * 240);
	CHECK(posAfter("\033L010\t").first == 18 * 288);
	// CR
	CHECK(posAfter("ABC\r") == std::pair(0, 0));
	CHECK(posAfter("\033L010ABC\r").first == 10 * 288);
}

TEST_CASE("PhilipsPrinter: tabs")
{
	auto tab = [](int column) { return std::pair(column * 288, 0); };
	CHECK(posAfter("\033(003,020,050.\t") == tab(3));
	CHECK(posAfter("\033(003,020,050.\t\t\t") == tab(50));
	CHECK(posAfter("\033(003,020,050.\t\t\t\t") == tab(50)); // no more tabs
	CHECK(posAfter("\033" "2\t") == tab(0));
	CHECK(posAfter("\033L010\033(003.\t") == tab(13));
	CHECK(posAfter("\033(010.\033E\t").first == 10 * 240);
	// clear some, also of the default ones
	CHECK(posAfter("\033(003,020,050.\033)003,020.\t") == tab(50));
	CHECK(posAfter("\033)008.\t") == tab(16));
	// not sorted: clears all, rest of the list is printed
	CHECK(posAfter("\033(020,010.\t") == tab(0));
	CHECK(posAfter("\033(020,010,030.") == tab(4));
	CHECK(posAfter("\033(0x\t") == tab(0));
	CHECK(posAfter("\033(300,010.\t") == tab(10)); // ignores just that one
	// stops at the first unknown position
	CHECK(posAfter("\033)009,016.") == tab(4));
	// at most 32
	auto list = [](int n) {
		std::string result = "\033(";
		for (int i = 1; i <= n; ++i) {
			result += (i == 1) ? "0" : ",0";
			result += char('0' + i / 10);
			result += char('0' + i % 10);
		}
		return result + '.';
	};
	CHECK(posAfter(list(32) + std::string(32, '\t')) == tab(32));
	CHECK(posAfter(list(33) + "\r\t") == tab(0));
}

TEST_CASE("PhilipsPrinter: line feed")
{
	CHECK(posAfter("A\n")          == std::pair(0, 72)); // includes CR
	CHECK(posAfter("A\013")        == std::pair(0, 72)); // VT
	CHECK(posAfter("\033B\n")      == std::pair(0, 48));
	CHECK(posAfter("\033B\033A\n") == std::pair(0, 72));
	CHECK(posAfter("\033T10\n")    == std::pair(0, 30));
	CHECK(posAfter("\033Z10\n")    == std::pair(0, 20));
	CHECK(posAfter("\033T00\n")    == std::pair(0, 0));
	CHECK(posAfter("\033T1x\n")    == std::pair(0, 72)); // invalid
}

TEST_CASE("PhilipsPrinter: margins")
{
	CHECK(posAfter("\033L136").first == 0); // would leave no room
	CHECK(posAfter("\033L078").first == 78 * 288);
	CHECK(posAfter("\033L079").first == 0);
	// fixed position, doesn't follow the pitch
	CHECK(posAfter("\033L010\033Q\r").first == 10 * 288);
	// text wraps at the right margin
	CHECK(posAfter("\033/020" "12345678901234567890") == std::pair(0, 72));
	CHECK(posAfter("\033/020" "123456789012345678901") == std::pair(288, 72));
	CHECK(posAfter(std::string(79, 'x')) == std::pair(79 * 288, 0));
	CHECK(posAfter(std::string(80, 'x')) == std::pair(0, 72));
	CHECK(posAfter(std::string(81, 'x')) == std::pair(288, 72));
	CHECK(posAfter("\033/081" + std::string(81, 'x')) == std::pair(288, 72)); // ignored
	// setting a margin drops the text before it
	CHECK(dotsOf("ABC\033L000") == Dots{});
}

TEST_CASE("PhilipsPrinter: parser")
{
	// known commands don't print their parameters
	for (auto str : {"\033(010,020."sv, "\033)010."sv, "\033" "2"sv, "\033O066"sv,
	                 "\033OI11"sv, "\033OS06"sv, "\033!"sv, "\033\""sv,
	                 "\033["sv, "\033]"sv, "\033p"sv, "\033q"sv, "\033\r"sv,
	                 "\033CI"sv, "\033C1"sv, "\007"sv, "\030"sv, "\001 "sv}) {
		CAPTURE(str);
		CHECK(posAfter(str) == std::pair(0, 0));
	}
	// unknown commands do, like on the real printer
	CHECK(posAfter("\033\\123").first == 3 * 288);
	CHECK(posAfter("\033$\033&\033f\033r") == std::pair(0, 0));
	// special symbols
	CHECK(posAfter("\001A").first == 288);
	CHECK(dotsOf("\001A") != dotsOf("A"));
	CHECK(dotsOf("\001@") == Dots{});
	// CAN drops text that's not yet printed
	CHECK(dotsOf("ABC\030") == Dots{});
	// image data isn't interpreted
	CHECK(posAfter("\033S0004\033\014\n\r"sv) == std::pair(4 * 36, 0));
}

TEST_CASE("PhilipsPrinter: images")
{
	// lowest bit is the top dot
	CHECK(dotsOf("\033S0001\001") == Dots{{0, 0}});
	CHECK(dotsOf("\033S0001\x80") == Dots{{0, 7 * 6}});
	// density follows the pitch
	CHECK(dotsOf("\033S0002\001\001")       == Dots{{0, 0}, {36, 0}});
	CHECK(dotsOf("\033E\033S0002\001\001") == Dots{{0, 0}, {30, 0}});
	CHECK(dotsOf("\033Q\033S0002\001\001") == Dots{{0, 0}, {21, 0}});
	CHECK(dotsOf("\033P\033S0002\001\001") == Dots{{0, 0}, {32, 0}});
	// or is given
	for (auto [density, step] : {std::pair("000", 48), std::pair("065", 48),
	                             std::pair("066", 40), std::pair("075", 40),
	                             std::pair("076", 36), std::pair("085", 36),
	                             std::pair("086", 32), std::pair("095", 32),
	                             std::pair("096", 24), std::pair("125", 24),
	                             std::pair("126", 21), std::pair("145", 21),
	                             std::pair("146", 12), std::pair("999", 12)}) {
		CAPTURE(density);
		CHECK(dotsOf("\033G"s + density + "0002\001\001") == Dots{{0, 0}, {step, 0}});
	}
	// ESC G doesn't influence the next ESC S
	CHECK(posAfter("\033G2400001\001\033S0001\001").first == 12 + 36);
	// double width
	CHECK(posAfter("\016\033S0001\001").first == 72);
	// continues on the next line
	CHECK(posAfter("\033S0639" + std::string(639, '\001')) == std::pair(639 * 36, 0));
	CHECK(posAfter("\033S0640" + std::string(640, '\001')) == std::pair(0, 72));
	CHECK(posAfter("\033S0641" + std::string(641, '\001')) == std::pair(36, 72));
	// empty image
	CHECK(posAfter("\033S0000A").first == 288);
}

TEST_CASE("PhilipsPrinter: styles")
{
	auto normal = dotsOf("H");
	REQUIRE(!normal.empty());
	CHECK(dotsOf("\033CBH") == merged(normal, shifted(normal, 24, 0)));
	CHECK(dotsOf("\033CDH") == merged(normal, shifted(normal, 0, 3)));
	CHECK(dotsOf("\033CB\033CD\033Cb\033CdH") == normal);
	// wide: every column is printed twice
	Dots wide;
	for (auto [x, y] : normal) {
		wide.emplace(2 * x, y);
		wide.emplace(2 * x + 48, y);
	}
	CHECK(dotsOf("\016H") == wide);
	// not bold in condensed, but double strike works
	auto condensed = dotsOf("\033QH");
	CHECK(dotsOf("\033Q\033CBH") == condensed);
	CHECK(dotsOf("\033Q\033CDH") == merged(condensed, shifted(condensed, 0, 3)));

	// half height, at the top or the bottom
	auto range = [](const Dots& dots) {
		auto [lo, hi] = std::ranges::minmax(dots, {}, &std::pair<int, int>::second);
		return std::pair(lo.second, hi.second);
	};
	CHECK(range(normal)             == std::pair(0, 6 * 6));
	CHECK(range(dotsOf("\033CSH")) == std::pair(0, 3 * 6));
	CHECK(range(dotsOf("\033CUH")) == std::pair(4 * 6, 7 * 6));
	CHECK(dotsOf("\033CSH").size() == normal.size());
	CHECK(dotsOf("\033CS\033CDH") == dotsOf("\033CSH"));
	CHECK(dotsOf("\033CS\033CsH") == normal);
	CHECK(dotsOf("\033CS\033CuH") == dotsOf("\033CSH")); // only ends subscript
	// italic and script: last one wins, the other comes back
	CHECK(dotsOf("\033CS\033CI\033CiH") == dotsOf("\033CSH"));
	CHECK(dotsOf("\033CI\033CSH") == dotsOf("\033CSH"));

	// italic: every row a bit further to the right, except the 9th
	auto slanted = [&](std::string_view prefix, auto shift) {
		Dots result;
		for (auto [x, y] : dotsOf(std::string(prefix) + "H")) {
			result.emplace(x + shift(y / 6), y);
		}
		return result;
	};
	auto coarse = [](int row) { return (8 - row) / 2 * 24; };
	auto fine   = [](int row) { return (8 - row) * 12; };
	CHECK(dotsOf("\033CIH")            == slanted("", coarse));
	CHECK(dotsOf("\033CB\033CIH")      == slanted("\033CB", fine));
	CHECK(dotsOf("\033!\033CIH")       == slanted("\033!", fine));
	CHECK(dotsOf("\033CI\xDB")         == dotsOf("\xDB"));
	CHECK(dotsOf("\033CI\033CiH")      == normal);
	CHECK(dotsOf("\033CS\033CIH")      == dotsOf("\033CIH"));
	CHECK(dotsOf("\033CI\033CS\033CsH") == dotsOf("\033CIH"));

	// letter quality
	auto lq = dotsOf("\033!H");
	CHECK(lq.size() > normal.size());
	CHECK(dotsOf("\033!\033\"H")      == normal);
	CHECK(dotsOf("\033!\033CDH")      == lq);
	CHECK(dotsOf("\033!\033CBH")      == merged(lq, shifted(lq, 24, 0)));
	CHECK(dotsOf("\033!\033QH")       == condensed);
	CHECK(dotsOf("\033!\033CSH")      == dotsOf("\033CSH"));

	// underline: 9th row, also below spaces, not below images
	CHECK(dotsOf("\033X \033Y ") == Dots{{0, 48}, {48, 48}, {96, 48}, {144, 48}, {192, 48}, {240, 48}});
	CHECK(dotsOf("\033X\033S0001\001") == Dots{{0, 0}});
}

TEST_CASE("PhilipsPrinter: pages")
{
	SECTION("no lines are lost") {
		TestPrinter p;
		for (int i = 0; i < 100; ++i) p.send("-\r\n");
		p.printer.flush();
		std::vector<int> lines;
		for (const auto& page : p.pages) {
			std::set<int> ys;
			for (auto [x, y] : page) ys.insert(y);
			lines.push_back(int(ys.size()));
		}
		CHECK(lines == std::vector{72, 28, 0});
		CHECK(p.formFeeds == 0);
	}
	SECTION("image over the end of the page") {
		TestPrinter p;
		p.send("\033T24");
		for (int i = 0; i < 71; ++i) p.send("\n");
		p.send("\033T22\n"); // 1 dot row before the end
		p.send("\033S0001\xFF");
		CHECK(p.page() == Dots{{0, 5178}});
		p.printer.flush();
		REQUIRE(p.pages.size() == 3);
		CHECK(p.pages[1] == Dots{{0, 0}, {0, 6}, {0, 12}, {0, 18}, {0, 24}, {0, 30}, {0, 36}});
	}
	SECTION("form feed") {
		TestPrinter p;
		p.send("A\014");
		CHECK(p.formFeeds == 1);
		CHECK(!p.pages[0].empty());
		CHECK(p.mark() == std::pair(0, 0));
		p.send("\014\014");
		CHECK(p.formFeeds == 3);
	}
	SECTION("reset") {
		TestPrinter p;
		p.send("A\r\n\033CB\016\033L010\033Tnot printed\033@");
		CHECK(p.mark() == std::pair(0, 0));
		p.send("\030H\r");
		CHECK(p.pages.size() == 2);
	}
	SECTION("flush prints the unfinished line") {
		TestPrinter p;
		p.send("H");
		CHECK(p.page().empty());
		p.printer.flush();
		CHECK(p.pages[0] == dotsOf("H"));
	}
	SECTION("flush with dots on the next page") {
		TestPrinter p;
		p.send("\033T66\014\033OI01\033T99\n\033T43\n"); // 3 dots before the end
		p.send("\033S0001\xFF");
		p.printer.flush();
		REQUIRE(p.pages.size() >= 3);
		CHECK((p.pages.end() - 3)->size() + (p.pages.end() - 2)->size() == 8);
		CHECK(p.pages.back().empty());
	}
}

TEST_CASE("PhilipsPrinter: page length and skip")
{
	// Print numbered lines, returns the number of lines on each page.
	auto linesPerPage = [](std::string_view setup, int num, PhilipsPrinter::DipSwitches dip = {}) {
		TestPrinter p;
		p.dip = dip;
		p.printer.reset();
		p.pages = {{}};
		p.send(setup);
		p.pages = {{}};
		for (int i = 0; i < num; ++i) p.send("-\r\n");
		p.printer.flush();
		std::vector<int> result;
		for (const auto& page : p.pages) {
			std::set<int> ys;
			for (auto [x, y] : page) ys.insert(y);
			if (!ys.empty()) result.push_back(int(ys.size()));
		}
		return result;
	};
	using V = std::vector<int>;
	CHECK(linesPerPage("", 100) == V{72, 28});
	CHECK(linesPerPage("\033O050", 100) == V{50, 50});
	CHECK(linesPerPage("\033O000", 100) == V{72, 28}); // ignored
	CHECK(linesPerPage("\033O220", 100) == V{84, 16}); // long pages are split
	CHECK(linesPerPage("\033O221", 100) == V{72, 28}); // ignored
	CHECK(linesPerPage("\033OI11", 100) == V{66, 34});
	CHECK(linesPerPage("\033OI00", 100) == V{72, 28}); // ignored
	CHECK(linesPerPage("\033OI99", 600) == V{84, 84, 84, 84, 84, 84, 84, 6, 6});
	// lines have the length at the moment of the command
	CHECK(linesPerPage("\033B\033O060\033A", 50) == V{40, 10});
	CHECK(linesPerPage("\033OS06", 100) == V{66, 34});
	CHECK(linesPerPage("\033OS06\033OS00", 100) == V{72, 28});
	CHECK(linesPerPage("\033OS72", 100) == V{72, 28}); // too long, ignored
	CHECK(linesPerPage("\033OI11\033OS06", 100) == V{60, 40});
	CHECK(linesPerPage("\033OS06\033OI11", 100) == V{66, 34}); // turns skip off
	// example in the NMS 1431 manual
	CHECK(linesPerPage("\033OI01\033OS02", 10) == V{4, 4, 2});
	// DIP switches
	CHECK(linesPerPage("", 100, {.pageInches = 11}) == V{66, 34});
	CHECK(linesPerPage("", 100, {.pageInches = 11, .perforationSkip = true}) == V{60, 40});
	CHECK(linesPerPage("\033OS00", 100, {.pageInches = 11, .perforationSkip = true}) == V{66, 34});

	SECTION("current position becomes the top of the page") {
		TestPrinter p;
		p.send("A\r\n\n\033OI01");
		CHECK(p.mark() == std::pair(0, 0));
		p.send("\r\n\n\n\n\n");
		CHECK(p.mark() == std::pair(0, 5 * 72));
		p.send("\n");
		CHECK(p.mark() == std::pair(0, 0));
	}
	SECTION("form feed on a long page") {
		TestPrinter p;
		p.send("\033OI30\014");
		CHECK(p.formFeeds == 1);
		CHECK(p.mark() == std::pair(0, 0));
	}
}

TEST_CASE("PhilipsPrinter: fan-fold paper")
{
	// All pages below each other must give the same result as a page that's
	// long enough for everything.
	auto strip = [](std::string_view setup, std::string_view str) {
		TestPrinter p;
		p.send(setup);
		p.send(str);
		p.printer.flush();
		return p.strip;
	};
	std::string text;
	for (int i = 0; i < 100; ++i) text += "\033CDg\033XA\033Y\r\n";
	std::string image = "\033T47";
	for (int i = 0; i < 30; ++i) image += "\033S0002\xFF\xA5\r\n";
	for (const auto& str : {text, image}) {
		auto expected = strip("\033OI99", str);
		CHECK(expected.size() > 300);
		CHECK(strip("", str) == expected);
		CHECK(strip("\033OI01", str) == expected);
		CHECK(strip("\033T05\033O003\033A", str) == expected);
	}
	// labels of 1 inch
	CHECK(strip("\033OI01", "\033S0001\001\014\033S0001\001\014\033S0001\001") ==
	      Dots{{0, 0}, {0, 432}, {0, 2 * 432}});
	// new page starts at the current position
	CHECK(strip("", "\n\n\033@\033S0001\001\r\n\033OI01\033S0001\001\014\033S0001\001") ==
	      Dots{{0, 144}, {0, 216}, {0, 216 + 432}});
	// also when that's below dots that are already on the next page
	CHECK(strip("\033OI01\033T99\n\033T43\n\033T15", "\033S0001\xFF\n\033OI02") ==
	      strip("\033T99\n\033T43\n\033T15", "\033S0001\xFF\n"));
}

TEST_CASE("PhilipsPrinter: buttons")
{
	TestPrinter p;
	p.send("\033T10H");
	CHECK(p.page().empty());
	p.printer.printPending();
	CHECK(p.page() == dotsOf("H"));
	CHECK(p.mark() == std::pair(288, 0)); // didn't move
	p.printer.buttonLineFeed();
	CHECK(p.printer.getY() == 72);
	CHECK(p.mark() == std::pair(288 + 12, 72)); // behind the previous mark

	p.printer.buttonLetterQuality();
	CHECK(p.printer.isLetterQuality());
	p.printer.buttonLetterQuality();
	CHECK(!p.printer.isLetterQuality());

	p.printer.buttonFormFeed();
	CHECK(p.printer.getY() == 0);
	CHECK(p.pages.size() == 2);
	CHECK(p.formFeeds == 0); // blank pages don't need to be saved
}

TEST_CASE("PhilipsPrinter: self-test")
{
	// Only the lines at the top of the page.
	auto top = [](const Dots& page, int lines) {
		Dots result;
		for (auto d : page) if (d.second < lines * 72) result.insert(d);
		return result;
	};
	// Like the picture in the service manual: the 1st line starts with a
	// space, the 2nd with a smiley.
	auto symbols = "\001A\001B\001C\001D\001E\001F\001G\001H\001I\001J\001K\001L\001M\001N\001O"
	               "\001P\001Q\001R\001S\001T\001U\001V\001W\001X\001Y\001Z\001[\001\\\001]\001^\001_"s;
	auto text = " !\"#$%&'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNO"s;
	auto expected = "\016   NMS1431/00\017      12NC. 8622 524 31009           Ver. JPH011\n"s
	              + " " + symbols + text + "\n"
	              + symbols + text + "P\n";
	auto lq = GENERATE(false, true);
	TestPrinter p;
	p.dip = {.pitch = PhilipsPrinter::Pitch::ELITE, .italic = true};
	p.send("abc"); // printed on the previous page
	p.printer.selfTest(lq);

	CHECK(top(p.page(), 3) == dotsOf((lq ? "\033!" : "") + expected));
	CHECK(std::ranges::count_if(p.pages, [](auto& d) { return !d.empty(); }) == 2);
	// the page is full, but not yet finished
	CHECK(p.printer.getX() == 0);
	CHECK(p.printer.getY() == 71 * 72);

	// back to the initial settings, except for the letter quality
	CHECK(p.printer.getPitch() == PhilipsPrinter::Pitch::ELITE);
	CHECK(p.printer.isLetterQuality() == lq);
	p.send("\014H\r");
	CHECK(p.page() == dotsOf((lq ? "\033!"s : ""s) + "\033E\033CIH"));
}

TEST_CASE("PhilipsPrinter: hex dump")
{
	TestPrinter p;
	p.dip.pitch = PhilipsPrinter::Pitch::CONDENSED;
	p.printer.setHexDump(true);
	CHECK(p.printer.isHexDump());
	// not interpreted, same layout as the picture in the service manual
	p.send("the quick brown \033@OG\r\n\0"sv);
	p.printer.printPending();
	CHECK(p.page() == dotsOf(
		"74  68  65  20  71  75  69  63  6B  20  62  72  6F  77  6E  20\n"
		"1B  40  4F  47  0D  0A  00"));
	p.printer.setHexDump(false);
	CHECK(!p.printer.isHexDump());
	CHECK(p.printer.getPitch() == PhilipsPrinter::Pitch::CONDENSED);
	p.send("H\r");
	CHECK(p.page() == dotsOf("\033QH"));

	// the last, incomplete, line is not lost
	p.printer.setHexDump(true);
	p.send("H");
	auto pages = p.pages.size();
	p.printer.setHexDump(false);
	CHECK(p.pages[pages - 1] == dotsOf("48"));
}

TEST_CASE("PhilipsPrinter: DIP switches")
{
	auto print = [](PhilipsPrinter::DipSwitches dip, std::string_view str) {
		TestPrinter p;
		p.dip = dip;
		p.printer.reset();
		p.send(str);
		p.send("\r");
		return p.page();
	};
	using enum PhilipsPrinter::Pitch;
	CHECK(print({}, "H0") == dotsOf("H0"));
	CHECK(print({.pitch = ELITE}, "HH")        == dotsOf("\033EHH"));
	CHECK(print({.pitch = CONDENSED}, "HH")    == dotsOf("\033QHH"));
	CHECK(print({.pitch = PROPORTIONAL}, "HH") == dotsOf("\033PHH"));
	CHECK(print({.italic = true}, "H")         == dotsOf("\033CIH"));
	CHECK(print({.italic = true}, "\033CiH")   == dotsOf("H"));
	CHECK(print({.slashedZero = true}, "0").size() > dotsOf("0").size());
	CHECK(print({.slashedZero = true}, "O") == dotsOf("O"));

	// changes only have effect after a reset
	TestPrinter p;
	p.dip.pitch = ELITE;
	p.send("  \r  ");
	CHECK(p.mark().first == 2 * 288);
	p.send("\033@  ");
	CHECK(p.mark().first == 2 * 240);
}
