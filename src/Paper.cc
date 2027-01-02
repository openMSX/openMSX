#include "Paper.hh"

#include "FileOperations.hh"
#include "PNG.hh"

#include "narrow.hh"
#include "small_buffer.hh"
#include "xrange.hh"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <ranges>
#include <utility>

namespace openmsx {

Paper::Paper(unsigned x, unsigned y, double dotSizeX, double dotSizeY)
	: buf(size_t(x) * size_t(y))
	, sizeX(x), sizeY(y)
{
	std::ranges::fill(buf, 255);
	setDotSize(dotSizeX, dotSizeY);
	addDamage(0, sizeY);
}

std::string Paper::save() const
{
	auto filename = FileOperations::getNextNumberedFileName(
		PRINT_DIR, "page", PRINT_EXTENSION);
	small_buffer<const uint8_t*, 4096> rowPointers(std::views::transform(xrange(sizeY),
		[&](size_t y) { return &buf[sizeX * y]; }));
	PNG::saveGrayscale(sizeX, rowPointers, filename);
	return filename;
}

void Paper::setDotSize(double dotSizeX, double dotSizeY)
{
	radiusX = dotSizeX * 0.5;
	radiusY = dotSizeY * 0.5;

	auto rx = int(16 * radiusX);
	auto ry = int(16 * radiusY);
	radius16 = ry;

	table.clear();
	table.resize(2 * (radius16 + 16), -(1 << 30));

	int offset = ry + 16;
	int rx2 = 2 * rx * rx;
	int ry2 = 2 * ry * ry;

	int x = 0;
	int y = ry;
	int de_x = ry * ry;
	int de_y = (1 - 2 * ry) * rx * rx;
	int e = 0;
	int sx = 0;
	int sy = rx2 * ry;
	while (sx <= sy) {
		table[offset - y - 1] = x;
		table[offset + y    ] = x;
		x    += 1;
		sx   += ry2;
		e    += de_x;
		de_x += ry2;
		if ((2 * e + de_y) > 0) {
			y    -= 1;
			sy   -= rx2;
			e    += de_y;
			de_y += rx2;
		}
	}

	x = rx;
	y = 0;
	de_x = (1 - 2 * rx) * ry * ry;
	de_y = rx * rx;
	e = 0;
	sx = ry2 * rx;
	sy = 0;
	while (sy <= sx) {
		table[offset - y - 1] = x;
		table[offset + y    ] = x;
		y    += 1;
		sy   += rx2;
		e    += de_y;
		de_y += rx2;
		if ((2 * e + de_x) > 0) {
			x -= 1;
			sx -= ry2;
			e += de_x;
			de_x += ry2;
		}
	}
}

void Paper::growTo(unsigned newSizeY)
{
	if (newSizeY <= sizeY) return;
	buf.resize(size_t(sizeX) * size_t(newSizeY), 255);
	addDamage(sizeY, newSizeY);
	sizeY = newSizeY;
}

void Paper::plot(double xPos, double yPos)
{
	int xx1 = std::max(int(floor(xPos - radiusX)), 0);
	int xx2 = std::min(int(ceil (xPos + radiusX)), int(sizeX));
	int yy1 = std::max(int(floor(yPos - radiusY)), 0);
	int yy2 = std::min(int(ceil (yPos + radiusY)), int(sizeY));
	if (yy1 < yy2) addDamage(yy1, yy2);

	int y = 16 * yy1 - int(16 * yPos) + 16 + radius16;
	for (auto yy : xrange(yy1, yy2)) {
		int x = 16 * xx1 - int(16 * xPos);
		for (auto xx : xrange(xx1, xx2)) {
			int sum = 0;
			for (auto i : xrange(16)) {
				int a = table[y + i];
				if (x < -a) {
					int t = 16 + a + x;
					if (t > 0) {
						sum += std::min(t, 2 * a);
					}
				} else {
					int t = a - x;
					if (t > 0) {
						sum += std::min(16, t);
					}
				}
			}
			dot(xx, yy) = narrow<uint8_t>(std::max(0, dot(xx, yy) - sum));
			x += 16;
		}
		y += 16;
	}
}

void Paper::addDamage(unsigned first, unsigned last)
{
	if (damageFirst == damageLast) {
		damageFirst = first;
		damageLast = last;
	} else {
		damageFirst = std::min(damageFirst, first);
		damageLast = std::max(damageLast, last);
	}
}

std::pair<unsigned, unsigned> Paper::takeDamage()
{
	return {std::exchange(damageFirst, 0), std::exchange(damageLast, 0)};
}

uint8_t& Paper::dot(unsigned x, unsigned y)
{
	assert(x < sizeX);
	assert(y < sizeY);
	return buf[y * sizeX + x];
}

} // namespace openmsx
