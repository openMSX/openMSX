// SPDX-License-Identifier: GPL-2.0-or-later
#include "catch.hpp"
#include "strCat.hh"

#include <array>

static std::string rValue()
{
	return "bar";
}

TEST_CASE("strCat")
{
	std::string str = "abc";
	std::string_view sr = "xyz";
	const char* literal = "foo";
	std::array<char, 100> buf; buf[0] = 'q'; buf[1] = 'u'; buf[2] = 'x'; buf[3] = '\0';
	char c = '-';
	unsigned char uc = 222;
	int m = -31;
	int i = 123456;
	float f = 6.28f;
	double d = -1.234;

	SECTION("zero") {
		CHECK(strCat() == "");
	}
	SECTION("one") {
		CHECK(strCat(rValue()) == "bar");
		CHECK(strCat(str) == "abc");
		CHECK(strCat(sr) == "xyz");
		CHECK(strCat(literal) == "foo");
		CHECK(strCat(buf.data()) == "qux");
		CHECK(strCat(c) == "-");
		CHECK(strCat(uc) == "222");
		CHECK(strCat(m) == "-31");
		CHECK(strCat(i) == "123456");
		CHECK(strCat(f) == "6.280000");
		CHECK(strCat(d) == "-1.234000");
		CHECK(strCat(hex_string<8>(i)) == "0001e240");
		CHECK(strCat(hex_string<4>(i)) == "e240");
		CHECK(strCat(hex_string<4, HexCase::upper>(i)) == "E240");
		CHECK(strCat(hex_string(Digits{5}, i)) == "1e240");
		CHECK(strCat(hex_string<HexCase::upper>(Digits{5}, i)) == "1E240");
		CHECK(strCat(hex_string(Digits{3}, i)) == "240");
		CHECK(strCat(hex_string(i)) == "1e240");
		CHECK(strCat(hex_string<HexCase::upper>(uint16_t(0xabcd))) == "ABCD");
		CHECK(strCat(hex_string(uint8_t(0))) == "0");
		CHECK(strCat(bin_string<16>(i)) == "1110001001000000");
		CHECK(strCat(bin_string<8>(i)) == "01000000");
		CHECK(strCat(bin_string(uint8_t(0))) == "0");
		CHECK(strCat(bin_string(uint8_t(11))) == "1011");
		CHECK(strCat(bin_string(uint8_t(131))) == "10000011");
		CHECK(strCat(bin_string(int8_t(11))) == "1011");
		CHECK(strCat(bin_string(int8_t(-11))) == "11110101");
		CHECK(strCat(bin_string(1234)) == "10011010010");
		CHECK(strCat(bin_string(uint64_t(123))) == "1111011");
		CHECK(strCat(bin_string(int64_t(-123))) == "1111111111111111111111111111111111111111111111111111111110000101");
		CHECK(strCat(dec_string<8>(i)) == "  123456");
		CHECK(strCat(dec_string<6>(i)) == "123456");
		CHECK(strCat(dec_string<4>(i)) == "3456");
		CHECK(strCat(spaces(5)) == "     ");
	}
	SECTION("two") {
		CHECK(strCat(str, i) == "abc123456");
		CHECK(strCat(str, m) == "abc-31");
		CHECK(strCat(str, uc) == "abc222");
		CHECK(strCat(i, str) == "123456abc");
		CHECK(strCat(m, str) == "-31abc");
		CHECK(strCat(uc, str) == "222abc");
		CHECK(strCat(buf.data(), i) == "qux123456");
		CHECK(strCat(literal, m) == "foo-31");
		CHECK(strCat(i, m) == "123456-31");
		CHECK(strCat(c, m) == "--31");
		CHECK(strCat(i, rValue()) == "123456bar");
		CHECK(strCat(spaces(4), i) == "    123456");
		CHECK(strCat(hex_string<3>(i), i) == "240123456");
		CHECK(strCat(c, hex_string<1>(i)) == "-0");
		CHECK(strCat(rValue(), uc) == "bar222");

		// these have special overloads
		CHECK(strCat(str, str) == "abcabc");
		CHECK(strCat(literal, str) == "fooabc");
		CHECK(strCat(c, str) == "-abc");
		CHECK(strCat(str, literal) == "abcfoo");
		CHECK(strCat(str, c) == "abc-");
		CHECK(strCat(rValue(), str) == "barabc");
		CHECK(strCat(str, rValue()) == "abcbar");
		CHECK(strCat(rValue(), rValue()) == "barbar");
		CHECK(strCat(literal, rValue()) == "foobar");
		CHECK(strCat(c, rValue()) == "-bar");
		CHECK(strCat(rValue(), literal) == "barfoo");
		CHECK(strCat(rValue(), c) == "bar-");
		CHECK(strCat(rValue(), sr) == "barxyz");
	}
	SECTION("three") {
		CHECK(strCat(str, str, str) == "abcabcabc");
		CHECK(strCat(i, m, c) == "123456-31-");
		CHECK(strCat(literal, buf.data(), rValue()) == "fooquxbar");

		// 1st an r-value is a special case
		CHECK(strCat(rValue(), i, literal) == "bar123456foo");
		CHECK(strCat(rValue(), uc, buf.data()) == "bar222qux");
	}
	SECTION("many") {
		CHECK(strCat(str, sr, literal, buf.data(), c, uc, m, i, rValue(), spaces(2), hex_string<2>(255)) ==
		      "abcxyzfooqux-222-31123456bar  ff");
		CHECK(strCat(rValue(), uc, buf.data(), c, spaces(2), str, i, hex_string<3>(9999), sr, literal, m) ==
		      "bar222qux-  abc12345670fxyzfoo-31");
	}
}

template<typename... Args>
static void testAppend(const std::string& expected, Args&& ...args)
{
	std::string s1;
	strAppend(s1, std::forward<Args>(args)...);
	CHECK(s1 == expected);

	std::string s2 = "abcdefghijklmnopqrstuvwxyz";
	strAppend(s2, std::forward<Args>(args)...);
	CHECK(s2 == ("abcdefghijklmnopqrstuvwxyz" + expected));
}

TEST_CASE("strAppend")
{
	std::string str = "mno";
	std::string_view sr = "rst";
	const char* literal = "ijklmn";
	std::array<char, 100> buf; buf[0] = 'd'; buf[1] = 'e'; buf[2] = '\0'; buf[3] = 'f';
	char c = '+';
	unsigned u = 4294967295u;
	long long ll = -876;

	SECTION("zero") {
		testAppend("");
	}
	SECTION("one") {
		testAppend("bar", rValue());
		testAppend("mno", str);
		testAppend("rst", sr);
		testAppend("ijklmn", literal);
		testAppend("de", buf.data());
		testAppend("+", c);
		testAppend("4294967295", u);
		testAppend("-876", ll);
		testAppend("          ", spaces(10));
		testAppend("fffffffc94", hex_string<10>(ll));
	}
	SECTION("many") {
		std::string s = "bla";
		strAppend(s, str, sr, literal, spaces(3));
		strAppend(s, buf.data(), c, u, ll, rValue());
		CHECK(s == "blamnorstijklmn   de+4294967295-876bar");
	}
}

TEST_CASE("strCat_if")
{
	SECTION("if only") {
		CHECK(strCat("foo", strCat_if(true, "bla", 42, ' ')) == "foobla42 ");
		CHECK(strCat("foo", strCat_if(false, "bla", 42, ' ')) == "foo");
	}

	SECTION("if else") {
		CHECK(strCat("x", strCat_if(true, "a").else_("b"), "y") == "xay");
		CHECK(strCat("x", strCat_if(false, "a").else_("b"), "y") == "xby");
		CHECK(strCat("x", strCat_if(false, "a").else_("b", 7, ' '), "y") == "xb7 y");
	}

	SECTION("if else_if else chain") {
		CHECK(strCat("bla", strCat_if(true, ' ').else_if(true, "t").else_("xyz"), "\n") == "bla \n");
		CHECK(strCat("bla", strCat_if(false, ' ').else_if(true, "t").else_("xyz"), "\n") == "blat\n");
		CHECK(strCat("bla", strCat_if(false, ' ').else_if(false, "t").else_("xyz"), "\n") == "blaxyz\n");
		CHECK(strCat("x", strCat_if(false, "a").else_if(true, "b", 7, ' ').else_("z"), "y") == "xb7 y");
	}

	SECTION("if else_if without else") {
		CHECK(strCat("x", strCat_if(false, "a").else_if(false, "b"), "y") == "xy");
		CHECK(strCat("x", strCat_if(false, "a").else_if(true, "b"), "y") == "xby");
	}

	SECTION("zero-arg branches are allowed") {
		CHECK(strCat("x", strCat_if(true), "y") == "xy");
		CHECK(strCat("x", strCat_if(false), "y") == "xy");
		CHECK(strCat("x", strCat_if(false, "a").else_if(true), "y") == "xy");
		CHECK(strCat("x", strCat_if(false, "a").else_if(false).else_(), "y") == "xy");
	}
}

TEST_CASE("lazy")
{
	SECTION("basic usage in strCat") {
		CHECK(strCat("a", strCat_lazy([&]{ return std::string("b"); }), "c") == "abc");
		CHECK(strCat("x", strCat_lazy([&]{ return 42; }), "y") == "x42y");
		CHECK(strCat(strCat_lazy([&]{ return "foo"; })) == "foo");
	}

	SECTION("lazy with strCat_if - condition true, lambda invoked") {
		int callCount = 0;
		CHECK(strCat("pre", strCat_if(true, strCat_lazy([&]{
			++callCount;
			return "mid";
		})), "suf") == "premidsuf");
		CHECK(callCount == 1);
	}

	SECTION("lazy with strCat_if - condition false, lambda not invoked") {
		int callCount = 0;
		CHECK(strCat("pre", strCat_if(false, strCat_lazy([&]{
			++callCount;
			return "mid";
		})), "suf") == "presuf");
		CHECK(callCount == 0);
	}

	SECTION("lazy with else_ - condition false, lambda invoked for else") {
		int callCount = 0;
		CHECK(strCat("x", strCat_if(false, "a").else_(strCat_lazy([&]{
			++callCount;
			return "b";
		})), "y") == "xby");
		CHECK(callCount == 1);
	}

	SECTION("lazy with else_ - condition true, else lambda not invoked") {
		int callCount = 0;
		CHECK(strCat("x", strCat_if(true, "a").else_(strCat_lazy([&]{
			++callCount;
			return "b";
		})), "y") == "xay");
		CHECK(callCount == 0);
	}

	SECTION("lazy with else_if - only invoked when that branch is taken") {
		int callCount = 0;
		CHECK(strCat("x", strCat_if(false, "a").else_if(true, strCat_lazy([&]{
			++callCount;
			return "b";
		})), "y") == "xby");
		CHECK(callCount == 1);
		callCount = 0;
		CHECK(strCat("x", strCat_if(true, "a").else_if(true, strCat_lazy([&]{
			++callCount;
			return "b";
		})), "y") == "xay");
		CHECK(callCount == 0);
	}

	SECTION("compare with/without lazy") {
		int i = 0;
		CHECK(strCat("a", strCat_if(false, STRCAT_LAZY(++i)), "z") == "az");
		CHECK(i == 0);
		CHECK(strCat("a", strCat_if(false, ++i), "z") == "az");
		CHECK(i == 1);
	}
}


#if 0

// Not part of the actual unittest. Can be used to (manually) inspect the
// quality of the generated code.

auto test1(int i) { return strCat(i); }
auto test1b(int i) { return std::to_string(i); }
auto test2(const char* s) { return strCat(s); }
auto test3(std::string_view s) { return strCat(s); }
auto test4(const std::string& s) { return strCat(s); }
auto test5() { return strCat("bla"); }
auto test6() { return strCat('a'); }
auto test7(char i) { return strCat('a', i, "bla"); }
auto test8(int i, unsigned u) { return strCat(i, u); }

auto testA1(const std::string& s1, const std::string& s2) { return strCat(s1, s2); }
auto testA2(const std::string& s1, const std::string& s2) { return s1 + s2; }

#endif
