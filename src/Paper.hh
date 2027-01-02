#ifndef PAPER_HH
#define PAPER_HH

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace openmsx {

/** Paper/Page rendering for printer emulation. */
class Paper
{
public:
	static constexpr std::string_view PRINT_DIR = "prints";
	static constexpr std::string_view PRINT_EXTENSION = ".png";

public:
	Paper(unsigned x, unsigned y, double dotSizeX, double dotSizeY);

	[[nodiscard]] std::string save() const;
	void setDotSize(double sizeX, double sizeY);
	/** Add blank space at the bottom, never makes the paper shorter. */
	void growTo(unsigned newSizeY);
	void plot(double x, double y);

	[[nodiscard]] unsigned getSizeX() const { return sizeX; }
	[[nodiscard]] unsigned getSizeY() const { return sizeY; }
	[[nodiscard]] std::span<const uint8_t> getLine(unsigned y) const {
		return {&buf[size_t(y) * sizeX], sizeX};
	}

	/** Returns the range of lines [first, last) that changed since the
	  * previous call. Initially that's the whole paper. */
	[[nodiscard]] std::pair<unsigned, unsigned> takeDamage();

private:
	uint8_t& dot(unsigned x, unsigned y);
	void addDamage(unsigned first, unsigned last);

private:
	std::vector<uint8_t> buf;
	std::vector<int> table;

	double radiusX;
	double radiusY;
	int radius16;

	unsigned sizeX;
	unsigned sizeY;

	unsigned damageFirst = 0;
	unsigned damageLast = 0;
};

} // namespace openmsx

#endif
