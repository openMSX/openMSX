#include "catch.hpp"

#include "KeyMatrixPosition.hh"

using namespace openmsx;

TEST_CASE("KeyMatrixPosition")
{
	SECTION("invalid") {
		KeyMatrixPosition pos;
		CHECK(!pos.isValid());
		CHECK(pos == KeyMatrixPosition());
	}
	SECTION("row and column") {
		KeyMatrixPosition pos(6, 5);
		CHECK(pos.isValid());
		CHECK(pos.getRow() == 6);
		CHECK(pos.getColumn() == 5);
		CHECK(pos.getMask() == (1 << 5));
		CHECK(pos.getRowCol() == ((6 << 3) | 5));
		CHECK(pos != KeyMatrixPosition());
		CHECK(pos != KeyMatrixPosition(6, 4));
		CHECK(pos != KeyMatrixPosition(5, 5));
	}
	SECTION("from a byte: row in the high nibble, column in the low nibble") {
		CHECK(KeyMatrixPosition(uint8_t(0x65)) == KeyMatrixPosition(6, 5));
		CHECK(KeyMatrixPosition(uint8_t(0x00)) == KeyMatrixPosition(0, 0));
		CHECK(KeyMatrixPosition(uint8_t(0xF7)) == KeyMatrixPosition(15, 7));
	}
	SECTION("all positions have their own getRowCol()") {
		for (unsigned row = 0; row < KeyMatrixPosition::NUM_ROWS; ++row) {
			for (unsigned col = 0; col < KeyMatrixPosition::NUM_COLS; ++col) {
				KeyMatrixPosition pos(row, col);
				CHECK(pos.getRowCol() < KeyMatrixPosition::NUM_ROWCOL);
				CHECK(pos.getRow() == row);
				CHECK(pos.getColumn() == col);
			}
		}
	}
}
