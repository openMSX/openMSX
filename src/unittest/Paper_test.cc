#include "catch.hpp"

#include "Paper.hh"

#include <utility>

using namespace openmsx;

TEST_CASE("Paper: damage")
{
	static constexpr auto NOTHING = std::pair(0u, 0u);
	Paper paper(100, 200, 4.0, 4.0);

	// a new paper is fully damaged, but it's only reported once
	CHECK(paper.takeDamage() == std::pair(0u, 200u));
	CHECK(paper.takeDamage() == NOTHING);

	// all lines touched by the dot
	paper.plot(50.0, 20.0);
	CHECK(paper.takeDamage() == std::pair(18u, 22u));

	// merge multiple changes
	paper.plot(10.0, 100.0);
	paper.plot(10.0, 50.0);
	CHECK(paper.takeDamage() == std::pair(48u, 102u));

	// outside the paper
	paper.plot(50.0, 300.0);
	CHECK(paper.takeDamage() == NOTHING);

	// only the added lines
	paper.growTo(150);
	CHECK(paper.takeDamage() == NOTHING);
	paper.growTo(250);
	CHECK(paper.takeDamage() == std::pair(200u, 250u));
}
