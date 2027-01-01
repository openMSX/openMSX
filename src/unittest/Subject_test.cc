// SPDX-License-Identifier: GPL-2.0-or-later
#include "catch.hpp"
#include "Subject.hh"

#include <cstdint>
#include <vector>

using namespace openmsx;

namespace {

// Subject without extra arguments (the classic usage).
struct Plain : Subject<Plain>
{
	void trigger() const { notify(); }
};

struct PlainObserver final : Observer<Plain>
{
	void update(const Plain& s) noexcept override { last = &s; ++count; }
	void subjectDeleted(const Plain& s) override { deleted = &s; }

	const Plain* last = nullptr;
	const Plain* deleted = nullptr;
	int count = 0;
};

// Subject that passes extra arguments to its observers.
struct Chip : Subject<Chip, unsigned, uint8_t>
{
	void write(unsigned reg, uint8_t value) const { notify(reg, value); }
};

struct ChipObserver final : Observer<Chip, unsigned, uint8_t>
{
	struct Write {
		const Chip* chip;
		unsigned reg;
		uint8_t value;
		bool operator==(const Write&) const = default;
	};

	void update(const Chip& chip, unsigned reg, uint8_t value) noexcept override {
		writes.emplace_back(&chip, reg, value);
	}

	std::vector<Write> writes;
};

} // namespace

TEST_CASE("Subject: no extra arguments")
{
	PlainObserver o1, o2;
	{
		Plain s;
		CHECK(!s.anyObservers());
		s.trigger(); // no observers, no problem

		s.attach(o1);
		CHECK(s.anyObservers());
		s.trigger();
		CHECK(o1.count == 1);
		CHECK(o1.last == &s);
		CHECK(o2.count == 0);

		s.attach(o2);
		s.trigger();
		CHECK(o1.count == 2);
		CHECK(o2.count == 1);

		s.detach(o1);
		s.trigger();
		CHECK(o1.count == 2);
		CHECK(o2.count == 2);

		// 'o2' must detach before (or when) the subject is deleted
		s.detach(o2);
		CHECK(!s.anyObservers());
	}
	CHECK(o1.deleted == nullptr);
	CHECK(o2.deleted == nullptr);
}

TEST_CASE("Subject: extra arguments")
{
	using W = ChipObserver::Write;
	Chip c1, c2;
	ChipObserver o1, o2;

	c1.write(1, 11); // nobody listens
	CHECK(o1.writes.empty());

	// one observer per subject
	c1.attach(o1);
	c2.attach(o2);
	c1.write(2, 22);
	c2.write(3, 33);
	c1.write(4, 44);
	CHECK(o1.writes == std::vector{W{&c1, 2, 22}, W{&c1, 4, 44}});
	CHECK(o2.writes == std::vector{W{&c2, 3, 33}});

	// one observer can also observe multiple subjects,
	// the 'subject' parameter then tells which one it was
	c2.attach(o1);
	c2.write(5, 55);
	CHECK(o1.writes == std::vector{W{&c1, 2, 22}, W{&c1, 4, 44}, W{&c2, 5, 55}});
	CHECK(o2.writes == std::vector{W{&c2, 3, 33}, W{&c2, 5, 55}});

	c1.detach(o1);
	c2.detach(o1);
	c2.detach(o2);
}
