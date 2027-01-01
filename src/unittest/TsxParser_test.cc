// SPDX-License-Identifier: GPL-2.0-or-later
#include "catch.hpp"
#include "TsxParser.hh"

#include <cstdint>
#include <vector>

// Regression tests for issue #2390:
// - Missing edge between consecutive blocks (Desperado, Bronx).
// - Missing edge at the end of the tape (Bounder).

TEST_CASE("TsxParser: consecutive standard blocks without a pause")
{
	using enum TsxParser::Level;
	constexpr auto pulse = TsxParser::makeSegment;

	std::vector<uint8_t> tape = {
		'Z', 'X', 'T', 'a', 'p', 'e', '!', 0x1a, 1, 20,
		0x10, 0, 0, 1, 0, 0xfe,
		0x10, 0, 0, 1, 0, 0xff,
	};

	// Each block has a pilot, two sync pulses and eight pairs of data pulses.
	constexpr size_t n = 3223 + 2 + 16;

	SECTION("The next pilot ends the last bit without a gap") {
		auto out = TsxParser(tape).stealOutput();
		REQUIRE(out.size() > n);
		CHECK(out[n - 1] == pulse(LOW, 855));
		CHECK(out[n] == pulse(HIGH, 2168));
	}

	SECTION("The final bit ends with an edge") {
		bool trailingMetadata = GENERATE(false, true);
		if (trailingMetadata) {
			tape.insert(tape.end(), {0x30, 1, 'x'});
		}
		auto out = TsxParser(tape).stealOutput();
		REQUIRE(out.size() == 2 * n + 1);
		CHECK(out[2 * n - 1] == pulse(HIGH, 1710));
		CHECK(out.back() == pulse(LOW, 2000));
	}

	SECTION("Silence already ends a low pulse") {
		tape.resize(10 + 6); // Only the first block
		auto out = TsxParser(tape).stealOutput();
		REQUIRE(out.size() == n);
		CHECK(out.back() == pulse(LOW, 855));
	}

	SECTION("A following pulse supplies the edge itself") {
		tape.insert(tape.end(), {0x13, 1, 100, 0});
		auto out = TsxParser(tape).stealOutput();
		REQUIRE(out.size() == 2 * n + 1);
		CHECK(out.back() == pulse(LOW, 100));
	}
}
