#include "catch.hpp"

#include "ParseUtils.hh"

using namespace openmsx;

TEST_CASE("ParseUtils: getLine")
{
	std::string_view text = "one\ntwo\r\nthree";
	CHECK(getLine(text) == "one");
	CHECK(getLine(text) == "two"); // 'CR LF': the CR is removed as well
	CHECK(getLine(text) == "three"); // last line without a newline
	CHECK(text.empty());
	CHECK(getLine(text).empty());

	std::string_view empty = "\n\nx";
	CHECK(getLine(empty).empty());
	CHECK(getLine(empty).empty());
	CHECK(getLine(empty) == "x");
}

TEST_CASE("ParseUtils: stripComments")
{
	CHECK(stripComments("abc") == "abc");
	CHECK(stripComments("abc # comment") == "abc ");
	CHECK(stripComments("# only a comment").empty());
	CHECK(stripComments("a#b#c") == "a");
}

TEST_CASE("ParseUtils: isSep")
{
	CHECK(isSep(' '));
	CHECK(isSep('\t'));
	CHECK(isSep('\r'));
	CHECK(!isSep('a'));
	CHECK(!isSep(','));
	CHECK(isSep(',', ','));
	CHECK(isSep(':', ',', ':'));
}

TEST_CASE("ParseUtils: getToken")
{
	std::string_view line = "one  two\tthree";
	CHECK(getToken(line) == "one");
	CHECK(line == "two\tthree"); // the separators after a token are removed
	CHECK(getToken(line) == "two");
	CHECK(getToken(line) == "three");
	CHECK(line.empty());
	CHECK(getToken(line).empty());

	std::string_view csv = "a, b,c";
	CHECK(getToken(csv, ',') == "a");
	CHECK(getToken(csv, ',') == "b");
	CHECK(getToken(csv, ',') == "c");
	CHECK(csv.empty());
}
