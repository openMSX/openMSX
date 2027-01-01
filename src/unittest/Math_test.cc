// SPDX-License-Identifier: GPL-2.0-or-later
#include "catch.hpp"
#include "Math.hh"

TEST_CASE("Math::clipToInt16")
{
	CHECK(Math::clipToInt16(-100000) == -32768);
	CHECK(Math::clipToInt16( -32769) == -32768);
	CHECK(Math::clipToInt16( -32768) == -32768);
	CHECK(Math::clipToInt16( -32767) == -32767);
	CHECK(Math::clipToInt16( -10000) == -10000);
	CHECK(Math::clipToInt16(    -10) ==    -10);
	CHECK(Math::clipToInt16(     -1) ==     -1);
	CHECK(Math::clipToInt16(      0) ==      0);
	CHECK(Math::clipToInt16(      1) ==      1);
	CHECK(Math::clipToInt16(     10) ==     10);
	CHECK(Math::clipToInt16(   9876) ==   9876);
	CHECK(Math::clipToInt16(  32766) ==  32766);
	CHECK(Math::clipToInt16(  32767) ==  32767);
	CHECK(Math::clipToInt16(  32768) ==  32767);
	CHECK(Math::clipToInt16( 100000) ==  32767);

	CHECK(Math::clipToInt16(-10'000'000'000LL) == -32768);
	CHECK(Math::clipToInt16(             17LL) ==     17);
	CHECK(Math::clipToInt16( 10'000'000'000LL) ==  32767);
}

TEST_CASE("Math::clipIntToByte")
{
	CHECK(Math::clipIntToByte(-100) ==   0);
	CHECK(Math::clipIntToByte( -27) ==   0);
	CHECK(Math::clipIntToByte(  -1) ==   0);
	CHECK(Math::clipIntToByte(   0) ==   0);
	CHECK(Math::clipIntToByte(   1) ==   1);
	CHECK(Math::clipIntToByte(  10) ==  10);
	CHECK(Math::clipIntToByte( 127) == 127);
	CHECK(Math::clipIntToByte( 128) == 128);
	CHECK(Math::clipIntToByte( 222) == 222);
	CHECK(Math::clipIntToByte( 255) == 255);
	CHECK(Math::clipIntToByte( 256) == 255);
	CHECK(Math::clipIntToByte( 257) == 255);
	CHECK(Math::clipIntToByte( 327) == 255);
}

static void testReverseNBits(unsigned x, unsigned n, unsigned expected)
{
	CHECK(Math::reverseNBits(x, n) == expected);
	CHECK(Math::reverseNBits(expected, n) == x);
}
TEST_CASE("Math::reverseNBits")
{
	testReverseNBits(0x0, 4, 0x0);
	testReverseNBits(0x1, 4, 0x8);
	testReverseNBits(0x2, 4, 0x4);
	testReverseNBits(0x3, 4, 0xC);
	testReverseNBits(0x4, 4, 0x2);
	testReverseNBits(0x8, 4, 0x1);
	testReverseNBits(0x6, 4, 0x6);
	testReverseNBits(0xE, 4, 0x7);
	testReverseNBits(0xF, 4, 0xF);
	testReverseNBits(0x00012345, 22, 0x0028B120);
	testReverseNBits(0x0010000F, 32, 0xF0000800);
}

static void testReverseByte(uint8_t x, uint8_t expected)
{
	CHECK(Math::reverseByte (x   ) == expected);
	CHECK(Math::reverseNBits(x, 8) == expected);

	CHECK(Math::reverseByte (expected   ) == x);
	CHECK(Math::reverseNBits(expected, 8) == x);
}
TEST_CASE("Math::reverseByte")
{
	testReverseByte(0x00, 0x00);
	testReverseByte(0x01, 0x80);
	testReverseByte(0x02, 0x40);
	testReverseByte(0x07, 0xE0);
	testReverseByte(0x12, 0x48);
	testReverseByte(0x73, 0xCE);
	testReverseByte(0x7F, 0xFE);
	testReverseByte(0x8C, 0x31);
	testReverseByte(0xAB, 0xD5);
	testReverseByte(0xE4, 0x27);
	testReverseByte(0xF0, 0x0F);
}

TEST_CASE("Math::floodRight")
{
	CHECK(Math::floodRight(0u) == 0);
	CHECK(Math::floodRight(1u) == 1);
	CHECK(Math::floodRight(2u) == 3);
	CHECK(Math::floodRight(3u) == 3);
	CHECK(Math::floodRight(4u) == 7);
	CHECK(Math::floodRight(5u) == 7);
	CHECK(Math::floodRight(6u) == 7);
	CHECK(Math::floodRight(7u) == 7);
	CHECK(Math::floodRight(8u) == 15);
	CHECK(Math::floodRight(9u) == 15);
	CHECK(Math::floodRight(15u) == 15);
	CHECK(Math::floodRight(16u) == 31);
	CHECK(Math::floodRight(32u) == 63);
	CHECK(Math::floodRight(64u) == 127);
	CHECK(Math::floodRight(12345u) == 16383);
	CHECK(Math::floodRight(0x7F001234u) == 0x7FFFFFFF);
	CHECK(Math::floodRight(0x80000000u) == 0xFFFFFFFF);
	CHECK(Math::floodRight(0xF0FEDCBAu) == 0xFFFFFFFF);
	CHECK(Math::floodRight(0x1234F0FEDCBAULL) == 0x1FFFFFFFFFFFULL);
	CHECK(Math::floodRight(uint8_t(0x12)) == uint8_t(0x1F));
	CHECK(Math::floodRight(uint16_t(0x2512)) == uint16_t(0x3FFF));
}

TEST_CASE("Math::rangeContainsMatch")
{
	auto bruteForce = [](uint32_t first, uint32_t last, uint32_t mask, uint32_t value) {
		for (uint32_t x = first; x <= last; ++x) {
			if ((x & mask) == value) return true;
		}
		return false;
	};
	// all 5-bit cases, also shifted to the top bits (carries beyond bit 31)
	for (uint32_t mask = 0; mask < 32; ++mask) {
		for (uint32_t value = 0; value < 32; ++value) {
			for (uint32_t first = 0; first < 32; ++first) {
				for (uint32_t last = first; last < 32; ++last) {
					bool expected = bruteForce(first, last, mask, value);
					INFO("first=" << first << " last=" << last << " mask=" << mask << " value=" << value);
					REQUIRE(Math::rangeContainsMatch(first, last, mask, value) == expected);
					REQUIRE(Math::rangeContainsMatch(first << 27, (last << 27) | 0x7FFFFFF,
					                                 mask << 27, value << 27) == expected);
				}
			}
		}
	}
	CHECK( Math::rangeContainsMatch(0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF));
	CHECK(!Math::rangeContainsMatch(0xFFFFFFFE, 0xFFFFFFFF, 0x00000003, 0x00000000));
	CHECK( Math::rangeContainsMatch(0, 0xFFFFFFFF, 0x0003FFFF, 0x00012345));
}

TEST_CASE("Math::div_mod_floor")
{
	auto test = [](int D, int d, int q, int r) {
		REQUIRE(d * q + r == D);
		auto qr = Math::div_mod_floor(D, d);
		CHECK(qr.quotient  == q);
		CHECK(qr.remainder == r);
	};
	test( 10,  3,  3,  1);
	test(-10,  3, -4,  2);
	test( 10, -3, -4, -2);
	test(-10, -3,  3, -1);

	test( 10,  2,  5,  0);
	test(-10,  2, -5,  0);
	test( 10, -2, -5,  0);
	test(-10, -2,  5,  0);
}
