/*
* Original copyright:
* -------------------------------------------------------------------
*    Copyright (C) 2019 Nuke.YKT
*
*    This program is free software; you can redistribute it and/or
*    modify it under the terms of the GNU General Public License
*    as published by the Free Software Foundation; either version 2
*    of the License, or (at your option) any later version.
*
*    This program is distributed in the hope that it will be useful,
*    but WITHOUT ANY WARRANTY; without even the implied warranty of
*    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
*    GNU General Public License for more details.
*
*
*     Yamaha YM2413 emulator
*     Thanks:
*         siliconpr0n.org(digshadow, John McMaster):
*             VRC VII decap and die shot.
*
*     version: 0.9
* -------------------------------------------------------------------
*
* See YM2413.hh for more info.
*/


#include "YM2413.hh"

#include "DeviceConfig.hh"
#include "GlobalSettings.hh"
#include "MSXException.hh"
#include "serialize.hh"

#include "Math.hh"
#include "cstd.hh"
#include "enumerate.hh"
#include "narrow.hh"
#include "one_of.hh"
#include "outer.hh"
#include "ranges.hh"
#include "unreachable.hh"
#include "xrange.hh"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstring>
#include <bit>
#include <functional>
#include <utility>
#include <string>

namespace openmsx {

[[nodiscard]] static constexpr bool is_rm_cycle(int cycle)
{
	return (11 <= cycle) && (cycle <= 16);
}
[[nodiscard]] static constexpr YM2413::RmNum rm_for_cycle(int cycle)
{
	return static_cast<YM2413::RmNum>(cycle - 11);
}

static constexpr auto logSinTab = [] {
	std::array<uint16_t, 256> result = {};
	//for (auto [i, r] : enumerate(result)) { msvc bug
	for (int i = 0; i < 256; ++i) {
		result[i] = narrow_cast<uint16_t>(cstd::round(-cstd::log2<8, 3>(cstd::sin<2>((double(i) + 0.5) * Math::pi / 256.0 / 2.0)) * 256.0));
	}
	return result;
}();
static constexpr auto expTab = [] {
	std::array<uint16_t, 256> result = {};
	//for (auto [i, r] : enumerate(result)) { msvc bug
	for (int i = 0; i < 256; ++i) {
		result[i] = narrow_cast<uint16_t>(cstd::round((cstd::exp2<6>(double(255 - i) / 256.0)) * 1024.0));
	}
	return result;
}();

constexpr std::array<YM2413::Patch, 15> YM2413::m_patches = {
	YM2413::Patch{0x1e, 2, 7, {0, 0}, {1, 1}, {1, 1}, {1, 0}, {0x1, 0x1}, {0, 0}, {0xd, 0x7}, {0x0, 0x8}, {0x0, 0x1}, {0x0, 0x7}},
	YM2413::Patch{0x1a, 1, 5, {0, 0}, {0, 1}, {0, 0}, {1, 0}, {0x3, 0x1}, {0, 0}, {0xd, 0xf}, {0x8, 0x7}, {0x2, 0x1}, {0x3, 0x3}},
	YM2413::Patch{0x19, 0, 0, {0, 0}, {0, 0}, {0, 0}, {1, 0}, {0x3, 0x1}, {2, 0}, {0xf, 0xc}, {0x2, 0x4}, {0x1, 0x2}, {0x1, 0x3}},
	YM2413::Patch{0x0e, 0, 7, {0, 0}, {0, 1}, {1, 1}, {1, 0}, {0x1, 0x1}, {0, 0}, {0xa, 0x6}, {0x8, 0x4}, {0x7, 0x2}, {0x0, 0x7}},
	YM2413::Patch{0x1e, 0, 6, {0, 0}, {0, 0}, {1, 1}, {1, 0}, {0x2, 0x1}, {0, 0}, {0xe, 0x7}, {0x0, 0x6}, {0x0, 0x2}, {0x0, 0x8}},
	YM2413::Patch{0x16, 0, 5, {0, 0}, {0, 0}, {1, 1}, {1, 0}, {0x1, 0x2}, {0, 0}, {0xe, 0x7}, {0x0, 0x1}, {0x0, 0x1}, {0x0, 0x8}},
	YM2413::Patch{0x1d, 0, 7, {0, 0}, {0, 1}, {1, 1}, {0, 0}, {0x1, 0x1}, {0, 0}, {0x8, 0x8}, {0x2, 0x1}, {0x1, 0x0}, {0x0, 0x7}},
	YM2413::Patch{0x2d, 2, 4, {0, 0}, {0, 0}, {1, 1}, {0, 0}, {0x3, 0x1}, {0, 0}, {0xa, 0x7}, {0x2, 0x2}, {0x0, 0x0}, {0x0, 0x7}},
	YM2413::Patch{0x1b, 0, 6, {0, 0}, {1, 1}, {1, 1}, {0, 0}, {0x1, 0x1}, {0, 0}, {0x6, 0x6}, {0x4, 0x5}, {0x1, 0x1}, {0x0, 0x7}},
	YM2413::Patch{0x0b, 3, 0, {0, 0}, {1, 1}, {0, 1}, {0, 0}, {0x1, 0x1}, {0, 0}, {0x8, 0xf}, {0x5, 0x7}, {0x7, 0x0}, {0x1, 0x7}},
	YM2413::Patch{0x03, 2, 1, {0, 0}, {0, 0}, {0, 0}, {1, 0}, {0x3, 0x1}, {2, 0}, {0xf, 0xe}, {0xa, 0x4}, {0x1, 0x0}, {0x0, 0x4}},
	YM2413::Patch{0x24, 0, 7, {0, 1}, {0, 1}, {0, 0}, {1, 0}, {0x7, 0x1}, {0, 0}, {0xf, 0xf}, {0x8, 0x8}, {0x2, 0x1}, {0x2, 0x2}},
	YM2413::Patch{0x0c, 0, 5, {0, 0}, {1, 1}, {1, 0}, {0, 1}, {0x1, 0x0}, {0, 0}, {0xc, 0xf}, {0x2, 0x5}, {0x2, 0x4}, {0x0, 0x2}},
	YM2413::Patch{0x15, 0, 3, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0x1, 0x1}, {1, 0}, {0xc, 0x9}, {0x9, 0x5}, {0x0, 0x0}, {0x3, 0x2}},
	YM2413::Patch{0x09, 0, 3, {0, 0}, {1, 1}, {1, 0}, {0, 0}, {0x1, 0x1}, {2, 0}, {0xf, 0xe}, {0x1, 0x4}, {0x4, 0x1}, {0x0, 0x3}},
};

// The tone sets of the YM2423, YMF281 and DS1001, from the upstream Nuked-OPLL
// code (patch_ym2423, patch_ymf281 and patch_ds1001 in opll.c).
constexpr std::array<std::array<YM2413::Patch, 15>, 3> YM2413::b_patches = {
	std::array<YM2413::Patch, 15>{ // YM2423 (OPLL-X)
		YM2413::Patch{0x1b, 0, 7, {0, 0}, {1, 1}, {1, 1}, {0, 0}, {0x1, 0x1}, {0, 0}, {0x9, 0x5}, {0x4, 0x4}, {0x1, 0x0}, {0x0, 0x5}},
		YM2413::Patch{0x12, 0, 4, {1, 1}, {0, 0}, {1, 1}, {1, 1}, {0x3, 0x1}, {1, 0}, {0xf, 0xf}, {0x3, 0x2}, {0xa, 0xe}, {0x0, 0x9}},
		YM2413::Patch{0x11, 0, 5, {0, 0}, {1, 0}, {1, 1}, {0, 0}, {0x1, 0x1}, {0, 2}, {0xf, 0xf}, {0x2, 0x2}, {0x5, 0x7}, {0x0, 0x5}},
		YM2413::Patch{0x28, 0, 7, {1, 1}, {0, 0}, {1, 1}, {1, 1}, {0x3, 0x2}, {0, 0}, {0xf, 0xf}, {0x3, 0x2}, {0x9, 0xb}, {0x0, 0x4}},
		YM2413::Patch{0x17, 0, 5, {0, 0}, {1, 0}, {1, 1}, {1, 1}, {0x2, 0x1}, {2, 0}, {0x5, 0x6}, {0x1, 0xf}, {0x7, 0x0}, {0x0, 0x9}},
		YM2413::Patch{0x18, 0, 6, {0, 0}, {0, 0}, {1, 1}, {1, 1}, {0x3, 0x0}, {0, 0}, {0xf, 0xf}, {0x7, 0x4}, {0x5, 0x8}, {0x0, 0x5}},
		YM2413::Patch{0x1c, 0, 7, {0, 0}, {1, 0}, {1, 1}, {1, 1}, {0x1, 0x1}, {0, 0}, {0x5, 0x7}, {0x1, 0x1}, {0x2, 0x2}, {0x0, 0x6}},
		YM2413::Patch{0x1b, 0, 7, {0, 1}, {1, 1}, {1, 1}, {1, 1}, {0x1, 0x4}, {0, 0}, {0x7, 0x3}, {0x3, 0xf}, {0x0, 0x0}, {0x0, 0x6}},
		YM2413::Patch{0x0d, 0, 3, {0, 0}, {1, 0}, {1, 1}, {1, 1}, {0x0, 0x0}, {1, 0}, {0x4, 0x6}, {0x2, 0xf}, {0x2, 0x0}, {0x0, 0x6}},
		YM2413::Patch{0x10, 0, 5, {0, 0}, {1, 0}, {1, 1}, {0, 0}, {0x0, 0x0}, {0, 2}, {0xf, 0xf}, {0x3, 0x3}, {0x2, 0x0}, {0x0, 0x4}},
		YM2413::Patch{0x1b, 0, 7, {0, 0}, {1, 1}, {1, 1}, {0, 0}, {0x1, 0x1}, {0, 0}, {0xc, 0x9}, {0x5, 0x6}, {0xf, 0xf}, {0x0, 0x6}},
		YM2413::Patch{0x1b, 0, 0, {1, 1}, {1, 1}, {1, 1}, {1, 1}, {0x9, 0x1}, {3, 0}, {0xf, 0xf}, {0x5, 0x3}, {0x7, 0xf}, {0x0, 0x2}},
		YM2413::Patch{0x11, 0, 3, {0, 1}, {1, 0}, {1, 1}, {0, 0}, {0x0, 0x2}, {2, 0}, {0x9, 0xb}, {0x4, 0x1}, {0xe, 0xf}, {0x0, 0x7}},
		YM2413::Patch{0x17, 0, 6, {0, 0}, {0, 0}, {1, 1}, {1, 1}, {0x0, 0x0}, {0, 0}, {0xd, 0xe}, {0x3, 0x1}, {0xb, 0xe}, {0x0, 0xb}},
		YM2413::Patch{0x0d, 0, 5, {0, 0}, {0, 0}, {1, 1}, {1, 1}, {0x1, 0x6}, {0, 0}, {0xf, 0xf}, {0x2, 0x4}, {0x2, 0x9}, {0x0, 0x9}},
	},
	std::array<YM2413::Patch, 15>{ // YMF281 (OPLL-P)
		YM2413::Patch{0x1a, 0, 7, {0, 0}, {1, 0}, {1, 1}, {0, 0}, {0x2, 0x1}, {0, 0}, {0xf, 0x6}, {0xf, 0x7}, {0x0, 0x1}, {0x0, 0x6}},
		YM2413::Patch{0x05, 0, 1, {0, 0}, {0, 0}, {1, 0}, {0, 1}, {0x0, 0x0}, {1, 0}, {0xf, 0x8}, {0x6, 0x3}, {0x8, 0x0}, {0x0, 0x3}},
		YM2413::Patch{0x16, 0, 0, {0, 0}, {0, 0}, {0, 0}, {1, 0}, {0x3, 0x1}, {2, 0}, {0xf, 0xd}, {0x2, 0x3}, {0x1, 0x0}, {0x1, 0x3}},
		YM2413::Patch{0x0b, 1, 7, {0, 0}, {0, 1}, {1, 1}, {1, 0}, {0x1, 0x1}, {0, 0}, {0xa, 0x6}, {0x8, 0x4}, {0x7, 0x1}, {0x0, 0x7}},
		YM2413::Patch{0x1e, 0, 6, {0, 0}, {0, 0}, {1, 1}, {1, 0}, {0x2, 0x1}, {0, 0}, {0xe, 0x7}, {0x1, 0x6}, {0x0, 0x2}, {0x0, 0x8}},
		YM2413::Patch{0x02, 1, 6, {0, 0}, {0, 1}, {1, 1}, {0, 0}, {0x0, 0x1}, {2, 0}, {0x9, 0x6}, {0xa, 0x1}, {0x2, 0x2}, {0x0, 0x7}},
		YM2413::Patch{0x1b, 0, 7, {0, 0}, {0, 1}, {1, 1}, {0, 0}, {0x1, 0x1}, {0, 0}, {0x8, 0x8}, {0x4, 0x3}, {0x1, 0x0}, {0x0, 0x7}},
		YM2413::Patch{0x0a, 0, 2, {0, 0}, {0, 0}, {1, 1}, {1, 1}, {0x7, 0x2}, {3, 0}, {0x6, 0x6}, {0x6, 0x4}, {0x4, 0x2}, {0x0, 0x7}},
		YM2413::Patch{0x07, 0, 3, {0, 0}, {1, 1}, {0, 1}, {0, 0}, {0x1, 0x1}, {0, 0}, {0xc, 0x7}, {0x5, 0x7}, {0x5, 0x0}, {0x1, 0x7}},
		YM2413::Patch{0x1e, 0, 7, {0, 0}, {0, 0}, {1, 0}, {1, 0}, {0x6, 0x1}, {1, 0}, {0xf, 0xf}, {0x2, 0x3}, {0xf, 0xf}, {0x0, 0x3}},
		YM2413::Patch{0x18, 0, 6, {0, 0}, {0, 0}, {1, 0}, {0, 0}, {0x0, 0x0}, {0, 0}, {0xf, 0xe}, {0x5, 0x3}, {0x2, 0x1}, {0x0, 0x3}},
		YM2413::Patch{0x24, 0, 7, {0, 1}, {0, 0}, {0, 0}, {1, 0}, {0x7, 0x1}, {0, 0}, {0xf, 0xf}, {0x8, 0x8}, {0x2, 0x0}, {0x2, 0x3}},
		YM2413::Patch{0x00, 0, 0, {0, 0}, {0, 1}, {1, 1}, {1, 0}, {0x5, 0x4}, {0, 0}, {0xf, 0xf}, {0xf, 0x3}, {0x7, 0xf}, {0x0, 0x5}},
		YM2413::Patch{0x03, 0, 7, {0, 0}, {0, 0}, {0, 1}, {0, 1}, {0xf, 0x1}, {0, 0}, {0xf, 0xe}, {0xc, 0x3}, {0x3, 0xf}, {0xf, 0xc}},
		YM2413::Patch{0x00, 0, 7, {0, 0}, {0, 0}, {1, 1}, {0, 0}, {0xa, 0x1}, {0, 0}, {0xb, 0x8}, {0xf, 0x4}, {0x0, 0xf}, {0x0, 0x5}},
	},
	std::array<YM2413::Patch, 15>{ // DS1001 (VRC7)
		YM2413::Patch{0x05, 0, 6, {0, 0}, {0, 0}, {0, 1}, {0, 0}, {0x3, 0x1}, {0, 0}, {0xe, 0x8}, {0x8, 0x1}, {0x4, 0x2}, {0x2, 0x7}},
		YM2413::Patch{0x14, 1, 5, {0, 0}, {0, 1}, {0, 0}, {1, 0}, {0x3, 0x1}, {0, 0}, {0xd, 0xf}, {0x8, 0x6}, {0x2, 0x1}, {0x3, 0x2}},
		YM2413::Patch{0x08, 1, 0, {0, 0}, {0, 0}, {0, 0}, {1, 1}, {0x1, 0x1}, {0, 0}, {0xf, 0xb}, {0xa, 0x2}, {0x2, 0x1}, {0x0, 0x2}},
		YM2413::Patch{0x0c, 0, 7, {0, 0}, {0, 1}, {1, 1}, {1, 0}, {0x1, 0x1}, {0, 0}, {0xa, 0x6}, {0x8, 0x4}, {0x6, 0x2}, {0x1, 0x7}},
		YM2413::Patch{0x1e, 0, 6, {0, 0}, {0, 0}, {1, 1}, {1, 0}, {0x2, 0x1}, {0, 0}, {0xe, 0x7}, {0x1, 0x6}, {0x0, 0x2}, {0x1, 0x8}},
		YM2413::Patch{0x06, 0, 0, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0x2, 0x1}, {0, 0}, {0xa, 0xe}, {0x3, 0x2}, {0xf, 0xf}, {0x4, 0x4}},
		YM2413::Patch{0x1d, 0, 7, {0, 0}, {0, 1}, {1, 1}, {0, 0}, {0x1, 0x1}, {0, 0}, {0x8, 0x8}, {0x2, 0x1}, {0x1, 0x0}, {0x1, 0x7}},
		YM2413::Patch{0x22, 2, 7, {0, 0}, {0, 0}, {1, 1}, {0, 0}, {0x3, 0x1}, {0, 0}, {0xa, 0x7}, {0x2, 0x2}, {0x0, 0x1}, {0x1, 0x7}},
		YM2413::Patch{0x25, 0, 0, {0, 0}, {0, 0}, {1, 0}, {1, 1}, {0x5, 0x1}, {0, 0}, {0x4, 0x7}, {0x0, 0x3}, {0x7, 0x0}, {0x2, 0x1}},
		YM2413::Patch{0x0f, 1, 7, {1, 0}, {0, 0}, {1, 0}, {1, 0}, {0x5, 0x1}, {0, 0}, {0xa, 0xa}, {0x8, 0x5}, {0x5, 0x0}, {0x1, 0x2}},
		YM2413::Patch{0x24, 0, 7, {0, 1}, {0, 1}, {0, 0}, {1, 0}, {0x7, 0x1}, {0, 0}, {0xf, 0xf}, {0x8, 0x8}, {0x2, 0x1}, {0x2, 0x2}},
		YM2413::Patch{0x11, 0, 6, {0, 0}, {1, 0}, {1, 1}, {1, 0}, {0x1, 0x3}, {0, 0}, {0x6, 0x7}, {0x5, 0x4}, {0x1, 0x1}, {0x8, 0x6}},
		YM2413::Patch{0x13, 0, 5, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0x1, 0x2}, {3, 0}, {0xc, 0x9}, {0x9, 0x5}, {0x0, 0x0}, {0x3, 0x2}},
		YM2413::Patch{0x0c, 0, 0, {0, 0}, {1, 1}, {1, 1}, {0, 0}, {0x1, 0x3}, {0, 0}, {0x9, 0xc}, {0x4, 0x0}, {0x3, 0xf}, {0x3, 0x6}},
		YM2413::Patch{0x0d, 0, 0, {0, 0}, {0, 1}, {1, 1}, {0, 1}, {0x1, 0x2}, {0, 0}, {0xc, 0xd}, {0x1, 0x5}, {0x5, 0x0}, {0x6, 0x6}},
	},
};

constexpr array_with_enum_index<YM2413::RmNum, YM2413::Patch> YM2413::r_patches = {
	YM2413::Patch{0x18, 1, 7, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0x1, 0x0}, {0, 0}, {0xd, 0x0}, {0xf, 0x0}, {0x6, 0x0}, {0xa, 0x0}},
	YM2413::Patch{0x00, 0, 0, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0x1, 0x0}, {0, 0}, {0xc, 0x0}, {0x8, 0x0}, {0xa, 0x0}, {0x7, 0x0}},
	YM2413::Patch{0x00, 0, 0, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0x5, 0x0}, {0, 0}, {0xf, 0x0}, {0x8, 0x0}, {0x5, 0x0}, {0x9, 0x0}},
	YM2413::Patch{0x00, 0, 0, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0x0, 0x1}, {0, 0}, {0x0, 0xf}, {0x0, 0x8}, {0x0, 0x6}, {0x0, 0xd}},
	YM2413::Patch{0x00, 0, 0, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0x0, 0x1}, {0, 0}, {0x0, 0xd}, {0x0, 0x8}, {0x0, 0x4}, {0x0, 0x8}},
	YM2413::Patch{0x00, 0, 0, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0x0, 0x1}, {0, 0}, {0x0, 0xa}, {0x0, 0xa}, {0x0, 0x5}, {0x0, 0x5}},
};

static constexpr std::array<uint8_t, 18> CH_OFFSET = {
	1, 2, 0, 1, 2, 3, 4, 5, 3, 4, 5, 6, 7, 8, 6, 7, 8, 0
};

static constexpr std::array<int8_t, 8> VIB_TAB = {0, 1, 2, 1, 0, -1, -2, -1};

// Compute envelope generator tables at compile time.
// These tables control the attack and release characteristics of the YM2413 sound chip.

using B4 = std::array<bool, 4>;
constexpr std::array<B4, 4> EG_STEP_HI = {
        B4{false, true, true, true},
        B4{false, false, false, true},
        B4{false, false, true, true},
        B4{false, false, false, false},
};

// Compute the attack envelope table
[[nodiscard]] constexpr auto computeAttackTable()
{
	std::array<std::array<std::array<uint8_t, 64 /*rate*/>, 4 /*timer*/>, 14 /*timer_shift*/> result = {};
	for (auto timer_shift : xrange(14)) {
		for (auto timer : xrange(4)) {
			for (auto rate : xrange(64)) {
				auto rate_hi = narrow<uint8_t>(rate >> 2);
				uint8_t rate_lo = rate & 3;
				bool inc_hi = EG_STEP_HI[timer][rate_lo];
				bool inc_lo = [&]() -> bool {
					if ((rate_hi < 12) && (rate_hi != 0)) {
						switch (timer_shift + rate_hi) {
						case 12: return true;
						case 13: return rate_lo & 2;
						case 14: return rate_lo & 1;
						}
					}
					return false;
				}();
				result[timer_shift][timer][rate] = [&]() -> uint8_t {
					if (rate_hi != 0xf) {
						int32_t shift = (rate_hi < 12)
						              ? inc_lo
						              : (rate_hi - 11 + inc_hi);
						if (shift > 0) {
							return narrow<uint8_t>(5 - shift);
						}
					}
					return 31;
				}();
			}
		}
	}
	return result;
}
static constexpr auto attack = computeAttackTable();

// Compute the uncompressed release envelope table
[[nodiscard]] constexpr auto computeReleaseTable()
{
	std::array<std::array<std::array<std::array<uint8_t, 64 /*rate*/>, 4 /*counter_state*/>, 4 /*timer*/>, 14 /*timer_shift*/> result = {};
	for (auto timer_shift : xrange(14)) {
		for (auto timer : xrange(4)) {
			for (auto rate : xrange(64)) {
				auto rate_hi = narrow<uint8_t>(rate >> 2);
				uint8_t rate_lo = rate & 3;
				bool inc_hi = EG_STEP_HI[timer][rate_lo];
				bool inc_lo = [&]() -> bool {
					if ((rate_hi < 12) && (rate_hi != 0)) {
						switch (timer_shift + rate_hi) {
						case 12: return true;
						case 13: return rate_lo & 2;
						case 14: return rate_lo & 1;
						}
					}
					return false;
				}();
				for (auto counter_state : xrange(4)) {
					bool i0 = rate_hi == 15 || (rate_hi == 14 && inc_hi);
					bool i1 = (rate_hi == 14 && !inc_hi) ||
					          (rate_hi == 13 && inc_hi) ||
					          (rate_hi == 13 && !inc_hi && (counter_state & 1)) ||
					          (rate_hi == 12 && inc_hi && (counter_state & 1)) ||
					          (rate_hi == 12 && !inc_hi && (counter_state == 3)) ||
					          (inc_lo && (counter_state == 3));
					int i01 = (i0 << 1) | i1;
					result[timer_shift][timer][counter_state][rate] = narrow<uint8_t>(i01);
				}
			}
		}
	}
	return result;
}

// Compress a table by deduplicating identical 64-element arrays
template<typename Table>
[[nodiscard]] constexpr auto compressTable(const Table& table)
{
	struct CompressedTable {
		std::array<std::array<std::array<uint8_t, 4>, 4>, 14> index;
		std::array<std::array<uint8_t, 64>, 64> data;
	};
	CompressedTable result = {};
	size_t out_n = 0;
	for (auto i : xrange(14)) {
		for (auto j : xrange(4)) {
			for (auto k : xrange(4)) {
				auto haystack = std::span{result.data.data(), out_n};
				auto it = std::ranges::find_if(haystack, [&](const auto& candidate) {
					return std::ranges::equal(table[i][j][k], candidate);
				});
				if (it != haystack.end()) {
					result.index[i][j][k] = narrow<uint8_t>(std::ranges::distance(haystack.begin(), it));
				} else {
					copy_to_range(table[i][j][k], result.data[out_n]);
					result.index[i][j][k] = narrow<uint8_t>(out_n);
					++out_n;
				}
			}
		}
	}
	return result;
}
static constexpr auto release = compressTable(computeReleaseTable());


// Debuggable

YM2413::Debuggable::Debuggable(
		MSXMotherBoard& motherBoard_, const std::string& name_,
		static_string_view description_)
	: SimpleDebuggable(motherBoard_, name_ + " regs", description_, 0x40)
{
}

uint8_t YM2413::Debuggable::read(unsigned address)
{
	const auto& ym2413 = OUTER(YM2413, debuggable);
	return ym2413.regs[address];
}

void YM2413::Debuggable::write(unsigned address, uint8_t value, EmuTime time)
{
	auto& ym2413 = OUTER(YM2413, debuggable);
	ym2413.pokeReg(narrow<uint8_t>(address), value, time);
}


// YM2413

static constexpr auto INPUT_RATE = unsigned(cstd::round(YM2413::CLOCK_FREQ / 72.0));

static constexpr static_string_view typeDescription(YM2413::Type type)
{
	return (type == YM2413::Type::Y8960) ? static_string_view("Y8960 OPLLEX")
	                                     : static_string_view("MSX-MUSIC");
}

YM2413::YM2413(const std::string& name_, const DeviceConfig& config, Type type_, Output output)
	: ResampledSoundDevice(config.getMotherBoard(), name_, typeDescription(type_), 9 + 5, INPUT_RATE, output)
	, attackPtr (/*dummy*/attack[0][0])
	, releasePtr(/*dummy*/release.data[0])
	, type(type_)
	, tooFastCallback(config.getGlobalSettings().getTooFastOpllAccessSetting())
	, debuggable(config.getMotherBoard(), getName(), typeDescription(type_))
{
	// copy ROM patches to array (for faster lookup)
	copy_to_range(m_patches, subspan(patches, 1));
	copy_to_range(b_patches, bankPatches);
	resetChip();

	registerSound(config);
}

YM2413::~YM2413()
{
	unregisterSound();
}

void YM2413::reset(EmuTime time)
{
	updateStream(time);
	resetChip();
	for (auto [reg, value] : enumerate(regs)) {
		notify(uint8_t(reg), value, time);
	}
}

void YM2413::resetChip()
{
	for (auto& w : writes) w.port = uint8_t(-1);
	write_fm_cycle = uint8_t(-1);
	write_data = fm_data = write_address = 0;
	fast_fm_rewrite = test_mode_active = false;

	eg_counter_state = 3;
	eg_timer = eg_timer_shift = eg_timer_shift_lock = eg_timer_lock = 0;
	attackPtr  = attack[eg_timer_shift_lock][eg_timer_lock];
	auto idx = release.index[eg_timer_shift_lock][eg_timer_lock][eg_counter_state];
	releasePtr = release.data[idx];
	std::ranges::fill(eg_state, EgState::release);
	std::ranges::fill(eg_level, 0x7f);
	std::ranges::fill(eg_dokon, false);
	eg_rate[0] = eg_rate[1] = 0;
	eg_sl[0] = eg_sl[1] = eg_out[0] = eg_out[1] = 0;
	eg_timer_shift_stop = false;
	eg_kon[0] = eg_kon[1] = eg_off[0] = eg_off[1] = false;

	std::ranges::fill(pg_phase, 0);
	std::ranges::fill(op_fb1, 0);
	std::ranges::fill(op_fb2, 0);

	op_mod = 0;
	op_phase[0] = op_phase[1] = 0;

	lfo_counter = lfo_am_counter = 0;
	lfo_vib_counter = lfo_am_out = 0;
	lfo_vib = VIB_TAB[lfo_vib_counter];
	lfo_am_step = lfo_am_dir = false;

	std::ranges::fill(fnum, 0);
	std::ranges::fill(block, 0);
	std::ranges::fill(vol8, 0);
	std::ranges::fill(inst, 0);
	std::ranges::fill(bank, 0);
	std::ranges::fill(sk_on, 0);
	for (auto i : xrange(uint8_t(9))) {
		p_inst[i] = getPatch(i);
		changeFnumBlock(i);
	}
	rhythm = testMode = 0;
	patches[0] = Patch(); // reset user patch, leave ROM patches alone
	c_dcm[0] = c_dcm[1] = c_dcm[2] = 0;

	rm_noise = 1; // any value except 0 (1 keeps the output the same as the original code)
	rm_tc_bits = 0;

	delay6 = delay7 = delay10 = delay11 = delay12 = 0;

	std::ranges::fill(regs, 0);
	latch = 0;
}

void YM2413::setVoiceRom(std::span<const uint8_t, VOICE_ROM_SIZE> rom)
{
	assert(type == Type::Y8960);
	for (auto b : xrange(4)) {
		for (auto i : xrange(15)) {
			auto& patch = (b == 0) ? patches[1 + i] : bankPatches[b - 1][i];
			for (auto reg : xrange(uint8_t(8))) {
				patch.writeReg(reg, rom[8 * ((15 + 3) * b + i) + reg]);
			}
		}
	}
}

template<uint32_t CYCLES> ALWAYS_INLINE const YM2413::Patch& YM2413::preparePatch1(bool use_rm_patches) const
{
	return (is_rm_cycle(CYCLES) && use_rm_patches)
	     ? r_patches[rm_for_cycle(CYCLES)]
	     : *p_inst[CH_OFFSET[CYCLES]];
}

template<uint32_t CYCLES> ALWAYS_INLINE uint32_t YM2413::envelopeKSLTL(const Patch& patch1, bool use_rm_patches) const
{
	constexpr uint32_t mcsel = ((CYCLES + 1) / 3) & 1;
	constexpr uint32_t ch = CH_OFFSET[CYCLES];

	auto ksl = uint32_t(p_ksl[ch]) >> patch1.ksl_t[mcsel];
	auto tl2 = [&] -> uint32_t {
		if ((rm_for_cycle(CYCLES) == one_of(RmNum::hh, RmNum::tom)) && use_rm_patches) {
			return inst[ch] << (2 + 1);
		} else if /*constexpr*/ (mcsel == 1) { // constexpr triggers compile error on visual studio
			return vol8[ch];
		} else {
			return patch1.tl2;
		}
	}();
	return ksl + tl2;
}

template<uint32_t CYCLES> ALWAYS_INLINE void YM2413::envelopeTimer1()
{
	if constexpr (CYCLES == 0) {
		eg_counter_state = (eg_counter_state + 1) & 3;
		auto idx = release.index[eg_timer_shift_lock][eg_timer_lock][eg_counter_state];
		releasePtr = release.data[idx];
	}
}

template<uint32_t CYCLES, bool TEST_MODE> ALWAYS_INLINE void YM2413::envelopeTimer2(bool& eg_timer_carry)
{
	if constexpr (TEST_MODE) {
		if (CYCLES == 0 && (eg_counter_state & 1) == 0) {
			eg_timer_lock = eg_timer & 3;
			eg_timer_shift_lock = /*likely*/(eg_timer_shift <= 13) ? eg_timer_shift : 0;
			eg_timer_shift = 0;

			attackPtr  = attack[eg_timer_shift_lock][eg_timer_lock];
			auto idx = release.index[eg_timer_shift_lock][eg_timer_lock][eg_counter_state];
			releasePtr = release.data[idx];
		}
		{ // EG timer
			bool timer_inc = (eg_counter_state != 3) ? false
				       : (CYCLES == 0)           ? true
								 : eg_timer_carry;
			auto timer_bit = (eg_timer & 1) + timer_inc;
			eg_timer_carry = timer_bit & 2;
			eg_timer = ((timer_bit & 1) << 17) | (eg_timer >> 1);
			if (testMode & 8) {
				const auto& write = writes[CYCLES];
				auto data = (write.port != uint8_t(-1)) ? write.value : write_data;
				eg_timer &= 0x2ffff;
				eg_timer |= (data << (16 - 2)) & 0x10000;
			}
		}
		if constexpr (CYCLES == 0) {
			eg_timer_shift_stop = false;
		} else if (!eg_timer_shift_stop && ((eg_timer >> 16) & 1)) {
			eg_timer_shift = CYCLES;
			eg_timer_shift_stop = true;
		}
	} else {
		if constexpr (CYCLES == 0) {
			if ((eg_counter_state & 1) == 0) {
				eg_timer_lock = eg_timer & 3;
				eg_timer_shift_lock = (eg_timer_shift > 13) ? 0 : eg_timer_shift;

				attackPtr  = attack[eg_timer_shift_lock][eg_timer_lock];
				auto idx = release.index[eg_timer_shift_lock][eg_timer_lock][eg_counter_state];
				releasePtr = release.data[idx];
			}
			if (eg_counter_state == 3) {
				eg_timer = (eg_timer + 1) & 0x3ffff;
				eg_timer_shift = narrow_cast<uint8_t>(Math::findFirstSet(eg_timer));
			}
		}
	}
}

template<uint32_t CYCLES> ALWAYS_INLINE bool YM2413::envelopeGenerate1()
{
	int32_t level = eg_level[(CYCLES + 16) % 18];
	bool prev2_eg_off   = eg_off[(CYCLES + 16) & 1];
	bool prev2_eg_kon   = eg_kon[(CYCLES + 16) & 1];
	bool prev2_eg_dokon = eg_dokon[(CYCLES + 16) % 18];

	using enum EgState;
	auto state = eg_state[(CYCLES + 16) % 18];
	if (prev2_eg_dokon) [[unlikely]] {
		eg_state[(CYCLES + 16) % 18] = attack;
	} else if (!prev2_eg_kon) {
		eg_state[(CYCLES + 16) % 18] = release;
	} else if ((state == attack) && (level == 0)) [[unlikely]] {
		eg_state[(CYCLES + 16) % 18] = decay;
	} else if ((state == decay) && ((level >> 3) == eg_sl[CYCLES & 1])) [[unlikely]] {
		eg_state[(CYCLES + 16) % 18] = sustain;
	}

	auto prev2_rate = eg_rate[(CYCLES + 16) & 1];
	int32_t next_level
	    = (state != attack && prev2_eg_off && !prev2_eg_dokon) ? 0x7f
	    : ((prev2_rate >= 60) && prev2_eg_dokon)                        ? 0x00
	                                                                    : level;
	auto step = [&] -> int {
		switch (state) {
		case attack:
			if (prev2_eg_kon && (level != 0)) [[likely]] {
				return (level ^ 0xfff) >> attackPtr[prev2_rate];
			}
			break;
		case decay:
			if ((level >> 3) == eg_sl[CYCLES & 1]) return 0;
			[[fallthrough]];
		case sustain:
		case release:
			if (!prev2_eg_off && !prev2_eg_dokon) {
				return releasePtr[prev2_rate];
			}
			break;
		default:
			UNREACHABLE;
		}
		return 0;
	}();
	eg_level[(CYCLES + 16) % 18] = narrow_cast<uint8_t>(next_level + step);

	return level == 0x7f; // eg_silent
}

// Is the operator that's handled in this cycle keyed on? Either via its
// channel or (in rhythm mode) via its rhythm instrument.
template<uint32_t CYCLES> ALWAYS_INLINE bool YM2413::isKeyOn(bool use_rm_patches) const
{
	bool result = sk_on[CH_OFFSET[CYCLES]] & 1;
	if (is_rm_cycle(CYCLES) && use_rm_patches) {
		switch (rm_for_cycle(CYCLES)) {
			using enum RmNum;
			case bd0:
			case bd1:
				result |= bool(rhythm & 0x10);
				break;
			case sd:
				result |= bool(rhythm & 0x08);
				break;
			case tom:
				result |= bool(rhythm & 0x04);
				break;
			case tc:
				result |= bool(rhythm & 0x02);
				break;
			case hh:
				result |= bool(rhythm & 0x01);
				break;
			default:
				break; // suppress warning
		}
	}
	return result;
}

template<uint32_t CYCLES> ALWAYS_INLINE void YM2413::envelopeGenerate2(const Patch& patch1, bool use_rm_patches)
{
	bool new_eg_off = eg_level[CYCLES] >= 124; // (eg_level[CYCLES] >> 2) == 0x1f;
	eg_off[CYCLES & 1] = new_eg_off;

	bool new_eg_kon = isKeyOn<CYCLES>(use_rm_patches);
	eg_kon[CYCLES & 1] = new_eg_kon;

	// Calculate rate
	using enum EgState;
	auto state_rate = eg_state[CYCLES];
	if (state_rate == release && new_eg_kon && new_eg_off) [[unlikely]] {
		state_rate = attack;
		eg_dokon[CYCLES] = true;
	} else {
		eg_dokon[CYCLES] = false;
	}

	eg_rate[CYCLES & 1] = envelopeRate<CYCLES>(patch1, use_rm_patches, new_eg_kon, new_eg_off, state_rate);
}

// The rate at which the envelope of the operator of this cycle changes.
//   kon: is the operator keyed on
//   off: is the envelope (close to) the maximum attenuation
//   state_rate: the envelope state, with a pending key-on already taken into account
template<uint32_t CYCLES> ALWAYS_INLINE uint8_t YM2413::envelopeRate(
	const Patch& patch1, bool use_rm_patches, bool kon, bool off, EgState state_rate) const
{
	constexpr uint32_t mcsel = ((CYCLES + 1) / 3) & 1;
	constexpr uint32_t ch = CH_OFFSET[CYCLES];
	using enum EgState;

	auto sk = sk_on[ch];
	auto rate4 = [&] {
		if (!kon && !(sk & 2) && mcsel == 1 && !patch1.et[mcsel]) {
			return 7 * 4;
		}
		if (kon && eg_state[CYCLES] == release && !off) {
			return 12 * 4;
		}
		bool tom_or_hh = (rm_for_cycle(CYCLES) == one_of(RmNum::tom, RmNum::hh)) && use_rm_patches;
		if (!kon && !mcsel && !tom_or_hh) {
			return 0 * 4;
		}
		return (state_rate == attack ) ?   patch1.ar4[mcsel]
		   :   (state_rate == decay  ) ?   patch1.dr4[mcsel]
		   :   (state_rate == sustain) ?   (patch1.et[mcsel] ? (0 * 4) : patch1.rr4[mcsel])
		   : /*(state_rate == release) ?*/ ((sk & 2) ? (5 * 4) : patch1.rr4[mcsel]);
	}();

	if (rate4 == 0) return 0;
	auto tmp = rate4 + (p_ksr_freq[ch] >> patch1.ksr_t[mcsel]);
	return narrow_cast<uint8_t>((tmp < 0x40) ? tmp
	                                         : (0x3c | (tmp & 3)));
}

// The direction (true: down) in which the AM steps from 'counter'.
// Only call this on a normal AM step, also when the test-mode makes the counter
// run faster. So then it mostly runs past the turning points: that gives a
// sawtooth.
[[nodiscard]] static constexpr bool amDirection(bool down, uint16_t counter)
{
	return down ? ((counter & 0x7f) != 0)
	            : ((counter & 0x69) == 0x69);
}

template<uint32_t CYCLES, bool TEST_MODE> ALWAYS_INLINE void YM2413::doLFO(bool& lfo_am_car)
{
	if constexpr (TEST_MODE) {
		// Update counter
		if constexpr (CYCLES == 17) {
			lfo_counter++;
			if (((lfo_counter & 0x3ff) == 0) || (testMode & 8)) {
				lfo_vib_counter = (lfo_vib_counter + 1) & 7;
				lfo_vib = VIB_TAB[lfo_vib_counter];
			}
			lfo_am_step = (lfo_counter & 0x3f) == 0;
		}

		// LFO AM
		auto am_inc = ((lfo_am_step || (testMode & 8)) && CYCLES < 9)
		            ? (lfo_am_dir | (CYCLES == 0))
		            : 0;

		if constexpr (CYCLES == 0) {
			if (lfo_am_step) lfo_am_dir = amDirection(lfo_am_dir, lfo_am_counter);
		}

		auto am_bit = (lfo_am_counter & 1) + am_inc + ((CYCLES < 9) ? lfo_am_car : false);
		if constexpr (CYCLES < 8) {
			lfo_am_car = am_bit & 2;
		}
		lfo_am_counter = uint16_t(((am_bit & 1) << 8) | (lfo_am_counter >> 1));

		// Reset LFO
		if (testMode & 2) {
			lfo_vib_counter = 0;
			lfo_vib = VIB_TAB[lfo_vib_counter];
			lfo_counter = 0;
			lfo_am_dir = false;
			lfo_am_counter &= 0xff;
		}
	} else {
		if constexpr (CYCLES == 17) {
			if (lfo_am_step) {
				lfo_am_dir = amDirection(lfo_am_dir, lfo_am_counter);
				lfo_am_counter = (lfo_am_counter + (lfo_am_dir ? -1 : 1)) & 0x1ff;
			}

			lfo_counter++;
			if ((lfo_counter & 0x3ff) == 0) {
				lfo_vib_counter = (lfo_vib_counter + 1) & 7;
				lfo_vib = VIB_TAB[lfo_vib_counter];
			}
			lfo_am_step = (lfo_counter & 0x3f) == 0;
		}
	}
	if constexpr (CYCLES == 17) {
		lfo_am_out = (lfo_am_counter >> 3) & 0x0f;
	}
}

template<uint32_t CYCLES, bool TEST_MODE> ALWAYS_INLINE void YM2413::doRhythm()
{
	if constexpr (TEST_MODE) {
		bool nbit = (rm_noise ^ (rm_noise >> 14)) & 1;
		nbit |= bool(testMode & 2);
		rm_noise = (nbit << 22) | (rm_noise >> 1);
	} else {
		// When test-mode does not interfere, the formula for a single step is:
		//    x = ((x & 1) << 22) ^ ((x & 0x4000) << 8) ^ (x >> 1);
		// From this we can easily derive the value of the noise bit (bit 0)
		// 13 and 16 steps in the future (see getPhase()). We can also
		// derive a formula that takes 18 steps at once.
		if constexpr (CYCLES == 17) {
			rm_noise = ((rm_noise & 0x1ff) << 14)
			         ^ ((rm_noise & 0x3ffff) << 5)
			         ^ (rm_noise & 0x7fc000)
			         ^ ((rm_noise >> 9) & 0x3fe0)
			         ^ (rm_noise >> 18);
		}
	}
}

template<uint32_t CYCLES> ALWAYS_INLINE uint32_t YM2413::getPhaseMod(uint8_t fb_t)
{
	bool ismod2 = ((rhythm & 0x20) && (CYCLES == one_of(12u, 13u)))
	            ? false
	            : (((CYCLES + 4) / 3) & 1);
	bool ismod3 = ((rhythm & 0x20) && (CYCLES == one_of(15u, 16u)))
	            ? false
	            : (((CYCLES + 1) / 3) & 1);

	if (ismod3) return op_mod << 1;
	if (ismod2) {
		constexpr uint32_t cycles9 = (CYCLES + 3) % 9;
		uint32_t op_fbsum = (op_fb1[cycles9] + op_fb2[cycles9]) & 0x7fffffff;
		return op_fbsum >> fb_t;
	}
	return 0;
}

template<uint32_t CYCLES> ALWAYS_INLINE void YM2413::doRegWrite()
{
	if (write_fm_cycle == CYCLES) [[unlikely]] {
		doRegWrite(CYCLES % 9);
	}
}

void YM2413::changeFnumBlock(uint32_t ch)
{
	static constexpr std::array<uint8_t, 16> KSL_TABLE = {
		0, 32, 40, 45, 48, 51, 53, 55, 56, 58, 59, 60, 61, 62, 63, 64
	};
	p_ksl[ch] = narrow_cast<uint8_t>(std::max(0, KSL_TABLE[fnum[ch] >> 5] - ((8 - block[ch]) << 3)) << 1);
	p_incr[ch] = narrow_cast<uint16_t>(fnum[ch] << block[ch]);
	p_ksr_freq[ch] = uint8_t((block[ch] << 1) | (fnum[ch] >> 8));
}

const YM2413::Patch* YM2413::getPatch(uint8_t channel) const
{
	auto i = inst[channel];
	auto b = bank[channel];
	return (i == 0 || b == 0) ? &patches[i] : &bankPatches[b - 1][i - 1];
}

NEVER_INLINE void YM2413::doRegWrite(uint8_t channel)
{
	if (write_address < 0x40) {
		write_fm_cycle = uint8_t(-1);
		doRegWrite(write_address & 0xf0, channel, fm_data);
	} else {
		write_address -= 0x40; // try again in 18 steps
	}
}

void YM2413::doRegWrite(uint8_t regBlock, uint8_t channel, uint8_t data)
{
	switch (regBlock) {
	case 0x10:
		fnum[channel] = uint16_t((fnum[channel] & 0x100) | data);
		changeFnumBlock(channel);
		break;
	case 0x20:
		fnum[channel] = uint16_t((fnum[channel] & 0xff) | ((data & 1) << 8));
		block[channel] = (data >> 1) & 7;
		changeFnumBlock(channel);
		sk_on[channel] = (data >> 4) & 3;
		break;
	case 0x30:
		vol8[channel] = uint8_t((data & 0x0f) << (2 + 1)); // pre-multiply by 8
		inst[channel] = (data >> 4) & 0x0f;
		p_inst[channel] = getPatch(channel);
		break;
	}
}

template<uint32_t CYCLES> ALWAYS_INLINE void YM2413::doIO()
{
	if (writes[CYCLES].port != uint8_t(-1)) [[unlikely]] {
		doIO((CYCLES + 1) % 18, writes[CYCLES]);
	}
}

NEVER_INLINE void YM2413::doIO(uint32_t cycles_plus_1, Write& write)
{
	write_data = write.value;
	if (write.port) {
		// data
		if (write_address < 0x10) {
			doModeWrite(write_address, write.value);
		} else if (write_address < 0x40) {
			write_fm_cycle = write_address & 0xf;
			fm_data = write.value;
			if (!fast_fm_rewrite && (write_fm_cycle == cycles_plus_1)) {
				write_address += 0x40; // postpone for 18 steps
			}
			// First fm-register write takes one cycle longer than
			// subsequent writes to the same register. When the address
			// is changed (even if to the same value) then there's again
			// one cycle penalty.
			fast_fm_rewrite = true;
		} else if ((type == Type::Y8960) && ((write_address & 0xf0) == 0x40)) {
			// A postponed fm write never shows up here: that adds 0x40
			// to 0x10-0x3f.
			if (uint8_t ch = write_address & 0x0f; ch < 9) {
				bank[ch] = write.value & 3;
				p_inst[ch] = getPatch(ch);
			}
		}
	} else {
		// address
		write_address = write.value;
		write_fm_cycle = uint8_t(-1); // cancel pending fm write
		fast_fm_rewrite = false;
	}

	write.port = uint8_t(-1);
}

void YM2413::Patch::writeReg(uint8_t reg, uint8_t value)
{
	auto slot = reg & 1;
	switch (reg) {
	case 0x00:
	case 0x01:
		setMulti(slot, value & 0x0f);
		setKSR(slot, (value >> 4) & 1);
		et[slot]  = (value >> 5) & 1;
		vib[slot] = (value >> 6) & 1;
		setAM(slot, (value >> 7) & 1);
		break;

	case 0x02:
		setKSL(0, (value >> 6) & 3);
		setTL(value & 0x3f);
		break;

	case 0x03:
		setKSL(1, (value >> 6) & 3);
		dcm = (value >> 3) & 3;
		setFB(value & 7);
		break;

	case 0x04:
	case 0x05:
		setDR(slot, value & 0x0f);
		setAR(slot, (value >> 4) & 0x0f);
		break;

	case 0x06:
	case 0x07:
		setRR(slot, value & 0x0f);
		sl[slot] = (value >> 4) & 0x0f;
		break;

	default:
		UNREACHABLE;
	}
}

void YM2413::doModeWrite(uint8_t address, uint8_t value)
{
	switch (address) {
	case 0x00: case 0x01: case 0x02: case 0x03:
	case 0x04: case 0x05: case 0x06: case 0x07:
		patches[0].writeReg(address, value);
		break;

	case 0x0e:
		rhythm = value & 0x3f;
		break;

	case 0x0f:
		testMode = value & 0x0f;
		break;
	}
}

template<uint32_t CYCLES> ALWAYS_INLINE int32_t YM2413::doOperator(bool eg_silent)
{
	bool ismod1 = ((rhythm & 0x20) && (CYCLES == one_of(14u, 15u)))
	            ? false
	            : (((CYCLES + 2) / 3) & 1);
	constexpr bool is_next_mod3 = ((CYCLES + 2) / 3) & 1; // approximate: will 'ismod3' possibly be true next step

	auto output = [&] -> int32_t {
		if (eg_silent) return 0;
		auto prev2_phase = op_phase[(CYCLES - 2) & 1];
		auto quarter = narrow_cast<uint8_t>((prev2_phase & 0x100) ? ~prev2_phase : prev2_phase);
		auto logSin = logSinTab[quarter];
		auto op_level = std::min(4095, logSin + (eg_out[(CYCLES - 2) & 1] << 4));
		uint32_t op_exp_m = expTab[op_level & 0xff];
		auto op_exp_s = op_level >> 8;
		if (prev2_phase & 0x200) {
			return /*unlikely*/(c_dcm[(CYCLES + 16) % 3] & (ismod1 ? 1 : 2))
			       ? ~0
			       : ~(op_exp_m >> op_exp_s);
		} else {
			return narrow<int32_t>(op_exp_m >> op_exp_s);
		}
	}();

	if (ismod1) {
		constexpr uint32_t cycles9 = (CYCLES + 1) % 9;
		op_fb2[cycles9] = op_fb1[cycles9];
		op_fb1[cycles9] = narrow_cast<int16_t>(output);
	}
	if (is_next_mod3) {
		op_mod = output & 0x1ff;
	}
	return output;
}

template<uint32_t CYCLES, bool TEST_MODE> ALWAYS_INLINE uint32_t YM2413::getPhase(uint8_t& rm_hh_bits)
{
	uint32_t phase = pg_phase[CYCLES];

	// Rhythm mode
	if constexpr (CYCLES == 12) {
		rm_hh_bits = narrow_cast<uint8_t>(phase >> (2 + 9));
	} else if (CYCLES == 16 && (rhythm & 0x20)) {
		rm_tc_bits = narrow_cast<uint8_t>(phase >> 8);
	}

	if (rhythm & 0x20) {
		auto rm_bit = [&] {
			bool rm_hh_bit2 = (rm_hh_bits >> (2 - 2)) & 1;
			bool rm_hh_bit3 = (rm_hh_bits >> (3 - 2)) & 1;
			bool rm_hh_bit7 = (rm_hh_bits >> (7 - 2)) & 1;
			bool rm_tc_bit3 = (rm_tc_bits >> (3 + 9 - 8)) & 1;
			bool rm_tc_bit5 = (rm_tc_bits >> (5 + 9 - 8)) & 1;
			return (rm_hh_bit2 ^ rm_hh_bit7)
			     | (rm_hh_bit3 ^ rm_tc_bit5)
			     | (rm_tc_bit3 ^ rm_tc_bit5);
		};
		auto noise_bit = [&] {
			// see comments in doRhythm()
			return (rm_noise >> (TEST_MODE ? 0 : (CYCLES + 1))) & 1;
		};
		switch (CYCLES) {
		case 12: { // HH
			auto b = rm_bit();
			return (b << 9) | ((b ^ noise_bit()) ? 0xd0 : 0x34);
		}
		case 15: { // SD
			auto rm_hh_bit8 = (rm_hh_bits >> (8 - 2)) & 1;
			return (rm_hh_bit8 << 9) | ((rm_hh_bit8 ^ noise_bit()) << 8);
		}
		case 16: // TC
			return (rm_bit() << 9) | 0x100;
		default:
			break; // suppress warning
		}
	}
	return phase >> 9;
}

template<uint32_t CYCLES> ALWAYS_INLINE uint32_t YM2413::phaseCalcIncrement(const Patch& patch1) const
{
	constexpr uint32_t mcsel = ((CYCLES + 1) / 3) & 1;
	constexpr uint32_t ch = CH_OFFSET[CYCLES];

	uint32_t incr = [&] {
		// Apply vibrato?
		if (patch1.vib[mcsel]) {
			// note: _must_ be '/ 256' rather than '>> 8' because of
			// round-to-zero for negative values.
			uint32_t freq = fnum[ch] << 1;
			freq += (int(freq) * lfo_vib) / 256;
			return (freq << block[ch]) >> 1;
		} else {
			return uint32_t(p_incr[ch]);
		}
	}();
	return (incr * patch1.multi_t[mcsel]) >> 1;
}

template<uint32_t CYCLES> ALWAYS_INLINE bool YM2413::keyOnEvent() const
{
	bool ismod = ((rhythm & 0x20) && (CYCLES == one_of(12u, 13u)))
	           ? false
	           : (((CYCLES + 4) / 3) & 1);
	return ismod ? eg_dokon[(CYCLES + 3) % 18]
	             : eg_dokon[CYCLES];
}

template<uint32_t CYCLES, bool TEST_MODE> ALWAYS_INLINE void YM2413::incrementPhase(uint32_t phase_incr, bool key_on_event)
{
	uint32_t pg_phase_next = ((TEST_MODE && (testMode & 4)) || key_on_event)
	              ? 0
	              : pg_phase[CYCLES];
	pg_phase[CYCLES] = pg_phase_next + phase_incr;
}

template<uint32_t CYCLES> ALWAYS_INLINE void YM2413::channelOutput(std::span<float*, 9 + 5> out, int32_t ch_out)
{
	auto outF = narrow_cast<float>(ch_out);
	switch (CYCLES) {
		case  4: *out[ 0]++ += outF; break;
		case  5: *out[ 1]++ += outF; break;
		case  6: *out[ 2]++ += outF; break;
		case 10: *out[ 3]++ += outF; break;
		case 11: *out[ 4]++ += outF; break;
		case 12: *out[ 5]++ += outF; break;
		case 14: *out[13]++ += (rhythm & 0x20) ? 2.0f * outF : 0.0f; break; // HH
		case 15: *out[11]++ += narrow_cast<float>(delay10); // TOM
		         delay10     = (rhythm & 0x20) ? 2 * ch_out : 0; break;
		case 16: *out[ 6]++ += narrow_cast<float>(delay6);
			 *out[ 9]++ += narrow_cast<float>(delay11); // BD
		         delay6      = (rhythm & 0x20) ? 0 : ch_out;
			 delay11     = (rhythm & 0x20) ? 2 * ch_out : 0; break;
		case 17: *out[ 7]++ += narrow_cast<float>(delay7);
			 *out[10]++ += narrow_cast<float>(delay12); // SD
		         delay7      = (rhythm & 0x20) ? 0 : ch_out;
			 delay12     = (rhythm & 0x20) ? 2 * ch_out : 0; break;
		case  0: *out[ 8]++ += (rhythm & 0x20) ? 0.0f : outF;
			 *out[12]++ += (rhythm & 0x20) ? 2.0f * outF : 0.0f; break; // TC
		default:
			break; // suppress warning
	}
}

template<uint32_t CYCLES, bool TEST_MODE> ALWAYS_INLINE uint8_t YM2413::envelopeOutput(uint32_t ksltl, int8_t am_t) const
{
	if (TEST_MODE && (testMode & 1)) {
		return 0;
	}
	int32_t level = eg_level[CYCLES] + ksltl + (am_t & lfo_am_out);
	return narrow_cast<uint8_t>(std::min(127, level));
}

// IS_IDLE: the chip is idle, see isIdle(). Then these parts have no effect, so
// they are skipped:
//  - the envelope generators: the state and level of the envelopes are stable
//  - register writes: there are none in progress
//  - the output of the channels: silence
//  - the carriers, except for their phase: they are silent, so nothing uses
//    the other values that are calculated for them
// This leaves stale values behind (e.g. in the pipeline registers of the last
// two operators). So the internal state is not always the same as without
// this optimization. That's fine: these values are only used for operators
// that are not silent, and by then they have been calculated again.
// (Not so for 'rm_tc_bits': that's not calculated again when the rhythm mode
// gets switched off. So we keep that one up to date.)
template<uint32_t CYCLES, bool TEST_MODE, bool IS_IDLE>
ALWAYS_INLINE void YM2413::step(Locals& l)
{
	if constexpr (CYCLES == 11) {
		// the value for 'use_rm_patches' is only meaningful in cycles 11..16
		// and it remains constant during that time.
		l.use_rm_patches = rhythm & 0x20;
	}
	const Patch& patch1 = preparePatch1<CYCLES>(l.use_rm_patches);
	constexpr uint32_t mcsel = ((CYCLES + 1) / 3) & 1;
	constexpr bool skip = IS_IDLE && (mcsel == 1); // carrier of an idle chip
	uint32_t ksltl = skip ? 0 : envelopeKSLTL<CYCLES>(patch1, l.use_rm_patches);
	envelopeTimer1<CYCLES>();
	bool eg_silent = IS_IDLE ? (eg_level[(CYCLES + 16) % 18] == 0x7f)
	                      : envelopeGenerate1<CYCLES>();
	envelopeTimer2<CYCLES, TEST_MODE>(l.eg_timer_carry);
	if constexpr (!IS_IDLE) {
		envelopeGenerate2<CYCLES>(patch1, l.use_rm_patches);
	}
	bool key_on_event = IS_IDLE ? false : keyOnEvent<CYCLES>();

	doLFO<CYCLES, TEST_MODE>(l.lfo_am_car);
	doRhythm<CYCLES, TEST_MODE>();
	uint32_t phaseMod = skip ? 0 : getPhaseMod<CYCLES>(patch1.fb_t);

	if constexpr (!IS_IDLE) {
		eg_sl[CYCLES & 1] = patch1.sl[mcsel];
	}
	auto patch2_am_t = patch1.am_t[mcsel];

	// While idle the caller already calculated this. Except for the last
	// operator: that comes after the LFO, which can change the vibrato.
	uint32_t phase_incr = (IS_IDLE && (CYCLES != 17)) ? l.idleIncr[CYCLES]
	                                               : phaseCalcIncrement<CYCLES>(patch1);
	if constexpr (!skip) {
		c_dcm[CYCLES % 3] = patch1.dcm;
	}

	if constexpr (!IS_IDLE) {
		doRegWrite<CYCLES>();
		doIO<CYCLES>();
	}

	auto output = doOperator<CYCLES>(eg_silent);
	if constexpr (!IS_IDLE) {
		channelOutput<CYCLES>(l.out, output >> 3);
	}

	if constexpr (!skip) {
		uint32_t pg_out = getPhase<CYCLES, TEST_MODE>(l.rm_hh_bits);
		op_phase[CYCLES & 1] = narrow_cast<uint16_t>(phaseMod + pg_out);
	} else if constexpr (IS_IDLE && (CYCLES == 16)) {
		// Only when idle: the top cymbal is a carrier, so it's skipped.
		// But 'rm_tc_bits' must remain up to date (see above), and
		// getPhase() calculates that.
		(void)getPhase<CYCLES, TEST_MODE>(l.rm_hh_bits);
	}
	incrementPhase<CYCLES, TEST_MODE>(phase_incr, key_on_event);

	if constexpr (!skip) {
		eg_out[CYCLES & 1] = envelopeOutput<CYCLES, TEST_MODE>(ksltl, patch2_am_t);
	}
}

void YM2413::generateChannels(std::span<float*> bufs, unsigned num)
{
	assert(bufs.size() == 9 + 5);
	std::array<float*, 9 + 5> out;
	copy_to_range(bufs, out);

	// Loop here (instead of in step18) seems faster. (why?)
	if (test_mode_active) [[unlikely]] {
		repeat(num, [&] { step18<true >(out); });
	} else if (auto idle = isIdle(); idle != Idle::NO) {
		// Only tested once per call (so not immediately when the chip
		// becomes idle): that keeps the overhead low while there is
		// sound. An idle chip remains idle till the next register write,
		// so at least for the whole of this call.
		std::ranges::fill(bufs, nullptr); // all channels are silent
		idleSamples(out, num, idle == Idle::FROZEN);
	} else {
		repeat(num, [&] { step18<false>(out); });
	}
	test_mode_active = testMode;
}

// --- Idle detection ---
//
// The chip is 'idle' when it produces silence and when it's certain that this
// remains so till the next register write. Then we can skip a part of the
// emulation, see step<IS_IDLE>(). But not everything, an idle chip is not standing
// still. These things go on and have an effect on the sound that is produced
// later:
//  - The envelope timer, the LFO (AM and vibrato) and the noise generator.
//  - The phase of all 18 operators. A key-on only restarts the phase of the
//    operators of that channel, and in rhythm mode the hi-hat, snare drum and
//    top cymbal use the phase of each other.
//  - Modulators that aren't at the maximum attenuation. After a key-off the
//    envelope of a modulator stays where it is (only the carrier is released).
//    So the modulator keeps on running, including its feedback. We don't hear
//    this, but the next note of that channel starts from that feedback state.
//
// For this the envelope of each operator must be in one of these two states:
//  - FROZEN: At the maximum attenuation and it stays there. So the output is
//      zero. That's the state after a reset. A carrier returns to it each
//      time its release has ended. A modulator only returns to it when it
//      fades out while the key is still on (a percussive tone).
//  - HELD: At a level that doesn't change (rate 0). The operator is not
//      silent. This is only OK for operators that we don't hear: the
//      modulators. That's the usual state of a modulator after a key-off.

template<uint32_t CYCLES> ALWAYS_INLINE YM2413::Idle YM2413::idleOperator(bool use_rm_patches) const
{
	using enum Idle;
	using enum EgState;
	constexpr bool mcsel = ((CYCLES + 1) / 3) & 1;

	// The envelope state must not change. That's so after:
	//  - key-off: the release state
	//  - key-on: the sustain state. That's left again via a key-off.
	// (In the other cases it changes, e.g. because of a pending key-on.)
	bool kon = isKeyOn<CYCLES>(use_rm_patches);
	if (eg_state[CYCLES] != (kon ? sustain : release)) return NO;

	// At the maximum attenuation? Then it remains there (in the two states
	// above).
	auto level = eg_level[CYCLES];
	if (level == 0x7f) return FROZEN;

	// Not silent. Do we hear it? The carriers, and in rhythm mode also
	// the hi-hat and the tom.
	if (mcsel) return NO;
	if (use_rm_patches && (rm_for_cycle(CYCLES) == one_of(RmNum::hh, RmNum::tom))) return NO;

	// A modulator, does its level change? Not after a key-off (rate 0),
	// and not in the sustain state of a non-percussive tone (also rate 0).
	// Levels 124-126 jump to 127.
	if (level >= 124) return NO;
	const Patch& patch1 = preparePatch1<CYCLES>(use_rm_patches);
	if (envelopeRate<CYCLES>(patch1, use_rm_patches, kon, false, eg_state[CYCLES]) != 0) return NO;
	return HELD;
}

// Returns FROZEN when all operators are, HELD when at least one of them is.
YM2413::Idle YM2413::isIdle() const
{
	using enum Idle;

	// No register write in progress.
	if (write_fm_cycle != uint8_t(-1)) return NO;
	if (std::ranges::any_of(writes, [](const auto& w) { return w.port != uint8_t(-1); })) return NO;

	// The envelopes are stable: envelopeGenerate1() has no effect.
	bool use_rm_patches = rhythm & 0x20;
	if (std::ranges::any_of(eg_dokon, std::identity{})) return NO;
	std::array<Idle, 18> ops;
	[&]<size_t... C>(std::index_sequence<C...>) {
		((ops[C] = idleOperator<C>(use_rm_patches)), ...);
	}(std::make_index_sequence<18>{});
	if (contains(ops, NO)) return NO;
	// The first two cycles of a sample still handle the envelope of the
	// last two operators of the previous sample. For that they use these
	// values, calculated two cycles earlier.
	if (eg_off[16 & 1] != (ops[16] == FROZEN)) return NO;
	if (eg_off[17 & 1] != (ops[17] == FROZEN)) return NO;
	if (eg_kon[16 & 1] != isKeyOn<16>(use_rm_patches)) return NO;
	if (eg_kon[17 & 1] != isKeyOn<17>(use_rm_patches)) return NO;
	if ((ops[17] == HELD) && (eg_rate[17 & 1] != 0)) return NO;

	// The last output of the carriers has left the pipeline.
	if ((delay6 | delay7 | delay10 | delay11 | delay12) != 0) return NO;

	return contains(ops, HELD) ? HELD : FROZEN;
}

// The noise generator is a LFSR: 'rm_noise' is a window of 23 bits on a bit
// sequence 's' with: s[t + 23] = s[t] ^ s[t + 14]. Or with polynomials over
// GF(2): x^23 = x^14 + 1. One sample is 18 steps. NOISE_JUMP[j] is the
// polynomial x^(18 * 2^j), so for 2^j samples.
static constexpr auto NOISE_JUMP = [] {
	auto mulX = [](uint32_t a) {
		a <<= 1;
		return (a & (1 << 23)) ? (a ^ ((1 << 23) | (1 << 14) | 1)) : a;
	};
	auto mul = [&](uint32_t a, uint32_t b) {
		uint32_t r = 0;
		for (int i = 22; i >= 0; --i) {
			r = mulX(r);
			if (b & (1 << i)) r ^= a;
		}
		return r;
	};
	std::array<uint32_t, 11> result = {};
	uint32_t g = 1;
	for (int i = 0; i < 18; ++i) g = mulX(g);
	for (auto& r : result) {
		r = g;
		g = mul(g, g);
	}
	return result;
}();
static_assert(NOISE_JUMP[0] == (1 << 18));
static_assert(NOISE_JUMP[1] == ((1 << 18) | (1 << 13) | (1 << 4))); // x^36

// Advance the envelope timer, the LFO and the noise generator by 'k' samples.
// Same result as 'k' times the non-test-mode variant of:
//    envelopeTimer1<0>(); envelopeTimer2<0>(); doLFO<17>(); doRhythm<17>();
void YM2413::advanceCounters(unsigned k)
{
	assert(k <= 1024);
	bool dummy = false;

	// Noise: for each bit in 'k' one jump. A jump with polynomial 'g'
	// takes the xor of the windows at the offsets of the bits in 'g'.
	for (unsigned j = 0, n = k; n; ++j, n >>= 1) {
		if (!(n & 1)) continue;
		uint64_t e = rm_noise; // extend the window from 23 to 45 bits
		e |= (( e        ^ (e >> 14)) & 0x1ff) << 23;
		e |= (((e >>  9) ^ (e >> 23)) & 0x1ff) << 32;
		e |= (((e >> 18) ^ (e >> 32)) & 0x00f) << 41;
		uint32_t r = 0;
		for (auto g = NOISE_JUMP[j]; g; g &= g - 1) {
			r ^= uint32_t(e >> std::countr_zero(g));
		}
		rm_noise = r & 0x7fffff;
	}

	// LFO: most samples only increment 'lfo_counter'. The others are: the
	// ones where the counter reaches a multiple of 64, and after that the
	// one where the tremolo steps.
	for (auto n = k; n; --n) {
		bool settled = !lfo_am_step
		            && (lfo_am_out == ((lfo_am_counter >> 3) & 0x0f));
		if (settled) {
			auto j = std::min(n, 0x3fu - (lfo_counter & 0x3f));
			lfo_counter = narrow_cast<uint16_t>(lfo_counter + j);
			n -= j;
			if (n == 0) break;
		}
		doLFO<17, false>(dummy);
	}

	// Envelope timer: it increments once per 4 samples. The last (at
	// least) 2 samples are done in the normal way, that sets all values
	// that are derived from the timer.
	if (k >= 6) {
		auto m = (k - 2) / 4;
		eg_timer = (eg_timer + m) & 0x3ffff;
		eg_timer_shift = narrow_cast<uint8_t>(Math::findFirstSet(eg_timer));
		k -= 4 * m;
	}
	repeat(k, [&] {
		envelopeTimer1<0>();
		envelopeTimer2<0, false>(dummy);
	});
}

// Emulate 'num' samples of an idle chip.
void YM2413::idleSamples(std::span<float*, 9 + 5> out, unsigned num, bool allFrozen)
{
	// The phase increment of each operator. While idle this only changes
	// when the vibrato LFO steps. That happens once per 1024 samples, in
	// cycle 17: there the last operator already uses the new increment.
	bool use_rm_patches = rhythm & 0x20;
	std::array<uint32_t, 18> incr;
	int incrVib = 256; // 'incr' is valid for this 'lfo_vib', initially: not valid
	auto updateIncrements = [&] {
		if (lfo_vib == incrVib) [[likely]] return;
		incrVib = lfo_vib;
		[&]<size_t... C>(std::index_sequence<C...>) {
			((incr[C] = phaseCalcIncrement<C>(preparePatch1<C>(use_rm_patches))), ...);
		}(std::make_index_sequence<18>{});
	};

	if (!allFrozen) {
		repeat(num, [&] {
			updateIncrements();
			step18<false, true>(out, incr.data());
		});
		return;
	}

	// All operators are silent: the chip wasn't used since the last reset,
	// or all modulators have faded out as well. Then nothing depends on the
	// phases. So it's enough to advance the phases and the counters, that's
	// a lot faster than going over the 18 operators for each sample.
	//
	// Except for the feedback history of the modulators: that still holds
	// their output of the last two samples, and the next note starts from
	// it. So right after the chip became silent we do the last two samples
	// in the normal way (that only adds zeros to 'out'), that clears it.
	auto isZero = [](auto x) { return x == 0; };
	bool cleared = std::ranges::all_of(op_fb1, isZero) && std::ranges::all_of(op_fb2, isZero);
	auto tail = cleared ? 0 : std::min(num, 2u);
	num -= tail;

	allowed_offset = std::max<int>(0, allowed_offset - 18 * narrow<int>(num)); // see writePort()
	while (num) {
		updateIncrements();
		// up to and including the sample where the LFO steps
		auto k = std::min(num, 0x400u - (lfo_counter & 0x3ff));
		for (auto i : xrange(17)) {
			pg_phase[i] += k * incr[i];
		}
		pg_phase[17] += (k - 1) * incr[17];
		if (rhythm & 0x20) {
			// see getPhase(): the phase of the top cymbal in the last sample
			rm_tc_bits = narrow_cast<uint8_t>((pg_phase[16] - incr[16]) >> 8);
		}
		advanceCounters(k);
		// the last operator in the last sample: after the LFO
		pg_phase[17] += phaseCalcIncrement<17>(preparePatch1<17>(use_rm_patches));
		num -= k;
	}
	repeat(tail, [&] { step18<false>(out); });
}

template<bool TEST_MODE, bool IS_IDLE>
NEVER_INLINE void YM2413::step18(std::span<float*, 9 + 5> out, const uint32_t* idleIncr)
{
	Locals l(out);
	l.idleIncr = idleIncr;

	step< 0, TEST_MODE, IS_IDLE>(l);
	step< 1, TEST_MODE, IS_IDLE>(l);
	step< 2, TEST_MODE, IS_IDLE>(l);
	step< 3, TEST_MODE, IS_IDLE>(l);
	step< 4, TEST_MODE, IS_IDLE>(l);
	step< 5, TEST_MODE, IS_IDLE>(l);
	step< 6, TEST_MODE, IS_IDLE>(l);
	step< 7, TEST_MODE, IS_IDLE>(l);
	step< 8, TEST_MODE, IS_IDLE>(l);
	step< 9, TEST_MODE, IS_IDLE>(l);
	step<10, TEST_MODE, IS_IDLE>(l);
	step<11, TEST_MODE, IS_IDLE>(l);
	step<12, TEST_MODE, IS_IDLE>(l);
	step<13, TEST_MODE, IS_IDLE>(l);
	step<14, TEST_MODE, IS_IDLE>(l);
	step<15, TEST_MODE, IS_IDLE>(l);
	step<16, TEST_MODE, IS_IDLE>(l);
	step<17, TEST_MODE, IS_IDLE>(l);

	allowed_offset = std::max<int>(0, allowed_offset - 18); // see writePort()
}

void YM2413::writePort(bool port, uint8_t value, EmuTime time)
{
	// The YM2413 application manual asks for a wait of 12 cycles (of its
	// 3.58MHz clock) after an address write and of 84 cycles after a data
	// write. Grauw measured on a turboR that the 12 cycles are exact, and
	// that too-fast data writes corrupt the previous data write (it gets
	// noticeable at about 75 cycles). See issue #935. This only informs
	// the user, the effect of such a write is emulated below.
	if (time < nextAllowedWrite) [[unlikely]] {
		tooFastCallback.execute(port ? 1 : 0, getName());
	}
	nextAllowedWrite = time + EmuDuration::hz(CLOCK_FREQ) * (port ? 84 : 12);

	updateStream(time);

	// Sub-sample position of this write: we emulate 18 steps at a time,
	// but a write takes effect at one specific step.
	auto [integral, fractional] = getEmuClock().getTicksTillAsIntFloat(time);
	auto cycle_offset = narrow_cast<int>(18 * fractional);
	assert(integral == 0);
	assert(cycle_offset >= 0);
	assert(cycle_offset < 18);

	// Hack: detect too-fast access and workaround that.
	//  Ideally we'd just pass this too-fast-access to the NukeYKT code,
	//  because it handles it 'fine' (as in "the same as the real
	//  hardware"). Possibly with a warning.
	//  Though currently in openMSX, when running at 'speed > 100%' we keep
	//  emulate the sound devices at 100% speed, but because CPU runs
	//  faster this can result in artificial too-fast-access. We need to
	//  solve this properly, but for now this hack should suffice.

	if (speedUpHack) [[unlikely]] {
		while (cycle_offset < allowed_offset) [[unlikely]] {
			float d = 0.0f;
			std::array<float*, 9 + 5> dummy = {
				&d, &d, &d, &d, &d, &d, &d, &d, &d,
				&d, &d, &d, &d, &d,
			};
			step18<false>(dummy); // discard result
		}
		// Need 12 cycles (@3.57MHz) wait after address-port access, 84 cycles
		// after data-port access. Divide by 4 to translate to our 18-step
		// timescale.
		allowed_offset = ((port ? 84 : 12) / 4) + cycle_offset;
	}

	writes[cycle_offset] = {.port = port, .value = value};
	// Not 'write_address': that's only updated by the emulation, so not yet
	// when the address was written in this same sample.
	if (port && (latch == 0xf)) {
		test_mode_active = true;
	}

	if (port == 0) {
		// The Y8960 also has the registers 0x40..0x48. Keep those from
		// landing on 0x00-0x08: 'regs' is also what a savestate is
		// restored from.
		latch = (type == Type::Y8960) ? value : (value & 0x3F);
	} else {
		if (latch < regs.size()) {
			regs[latch] = value; // only needed for peekRegs()
		}
		notify(latch, value, time);
	}
}

void YM2413::pokeReg(uint8_t reg, uint8_t value, EmuTime time)
{
	updateStream(time);
	setReg(reg, value);
	notify(reg, value, time);
}

void YM2413::setReg(uint8_t reg, uint8_t value)
{
	regs[reg] = value;
	if (reg < 0x10) {
		doModeWrite(reg, value);
	} else {
		if (uint8_t ch = reg & 0xf; ch < 9) {
			doRegWrite(reg & 0xf0, ch, value);
		}
	}
}

std::span<const uint8_t, 64> YM2413::peekRegs() const
{
	return regs;
}

void YM2413::setOutputRate(unsigned hostSampleRate, double speed)
{
	ResampledSoundDevice::setOutputRate(hostSampleRate, speed);
	speedUpHack = speed > 1.0;
}

float YM2413::getAmplificationFactorImpl() const
{
	return 1.0f / 256.0f;
}

std::string YM2413::getChannelDisplayName(unsigned channel) const
{
	assert(channel < (9 + 5));
	if (channel < 9) {
		return strCat(channel + 1);
	} else {
		static constexpr std::array<std::string_view, 5> names = {
			"BD"sv, "SD"sv, "TOM"sv, "TC"sv, "HH"sv
		};
		return std::string(names[channel - 9]);
	}
}

static constexpr auto egStateInfo = std::to_array<enum_string<YM2413::EgState>>({
	{ "attack",  YM2413::EgState::attack },
	{ "decay",   YM2413::EgState::decay },
	{ "sustain", YM2413::EgState::sustain },
	{ "release", YM2413::EgState::release },
});
SERIALIZE_ENUM(YM2413::EgState, egStateInfo);

template<typename Archive>
void YM2413::Write::serialize(Archive& ar, unsigned /*version*/)
{
	ar.serialize("port", port,
	             "value", value);
}

// Restore the state that follows from the register values:
//   fnum, block, p_ksl, p_incr, p_ksr_freq, sk_on, vol8,
//   inst, p_inst, rhythm, testMode, patches[0]
// (p_inst also needs 'bank').
void YM2413::restoreFromRegs()
{
	for (auto i : xrange(uint8_t(64))) {
		setReg(i, regs[i]);
	}
}

// The state of the chip itself.
//   chipVersion 1: initial version
//   chipVersion 2: added 'bank'
// Up to YM2413 version 2 this was a separate class with its own version
// number, see serializeLegacy().
template<typename Archive>
void YM2413::serializeChip(Archive& ar, unsigned version)
{
	ar.serialize("writes", writes,
	             "write_data", write_data,
	             "fm_data", fm_data,
	             "write_address", write_address,
	             "write_fm_cycle", write_fm_cycle,
	             "fast_fm_rewrite", fast_fm_rewrite,
	             "test_mode_active", test_mode_active);

	ar.serialize("eg_timer", eg_timer,
	             "eg_sl", eg_sl,
	             "eg_out", eg_out,
	             "eg_counter_state", eg_counter_state,
	             "eg_timer_shift", eg_timer_shift,
	             "eg_timer_shift_lock", eg_timer_shift_lock,
	             "eg_timer_lock", eg_timer_lock,
	             "eg_state", eg_state,
	             "eg_level", eg_level,
	             "eg_rate", eg_rate,
	             "eg_dokon", eg_dokon,
	             "eg_kon", eg_kon,
	             "eg_off", eg_off,
	             "eg_timer_shift_stop", eg_timer_shift_stop,
	             "pg_phase", pg_phase);

	ar.serialize("op_fb1", op_fb1,
	             "op_fb2", op_fb2,
	             "op_mod", op_mod,
	             "op_phase", op_phase,
	             "lfo_counter", lfo_counter,
	             "lfo_am_counter", lfo_am_counter,
	             "lfo_vib_counter", lfo_vib_counter,
	             "lfo_am_out", lfo_am_out,
	             "lfo_am_step", lfo_am_step,
	             "lfo_am_dir", lfo_am_dir);

	ar.serialize("rm_noise", rm_noise,
	             "rm_tc_bits", rm_tc_bits,
	             "c_dcm", c_dcm,
	             "regs", regs,
	             "latch", latch);
	if (ar.versionAtLeast(version, 2)) {
		ar.serialize("bank", bank);
	}

	if constexpr (Archive::IS_LOADER) {
		// restore redundant state
		attackPtr = attack[eg_timer_shift_lock][eg_timer_lock];
		auto idx = release.index[eg_timer_shift_lock][eg_timer_lock][eg_counter_state];
		releasePtr = release.data[idx];

		lfo_vib = VIB_TAB[lfo_vib_counter];

		delay6 = delay7 = delay10 = delay11 = delay12 = 0;

		if (ar.versionBelow(version, 2)) {
			std::ranges::fill(bank, 0);
		}
		restoreFromRegs();
	}
}

// Load a savestate from before YM2413 version 3.
//
// Back then the chip emulation was a separate (polymorphic) class, stored in a
// nested "ym2413" tag, and there were several of those 'cores':
//  - "YM2413-NukeYKT": the only one that is left. It is loaded completely.
//  - "YM2413-Okazaki" and "YM2413-Jarek-Burczynski": removed (less accurate)
//    cores. Their internal state can't be translated, so only the registers
//    (and the register latch) are taken over. Notes that were playing start
//    again from their attack phase.
//  - "YM2413-Original-NukeYKT": a core that was only meant for debugging, it
//    didn't store anything. The chip is left in its reset state.
template<typename Archive>
void YM2413::serializeLegacy(Archive& ar)
{
	ar.beginTag("ym2413");
	std::string coreType;
	ar.attribute("type", coreType);
	// the version of the core class, the attribute is omitted for version 1
	auto coreVersion = ar.template findAttributeAs<unsigned>("version").value_or(1);

	if (coreType == "YM2413-NukeYKT") {
		serializeChip(ar, coreVersion);
	} else if (coreType == one_of("YM2413-Okazaki", "YM2413-Jarek-Burczynski")) {
		// Both cores stored their registers in the same way:
		//   core version 2: 'registers' no longer inside a "YM2413Core" tag
		//   core version 4: added 'registerLatch'
		if (coreVersion < 2) ar.beginTag("YM2413Core");
		ar.serialize("registers", regs);
		if (coreVersion < 2) ar.endTag("YM2413Core");
		if (coreVersion >= 4) {
			ar.serialize("registerLatch", latch);
		}
		restoreFromRegs();
	} else if (coreType == "YM2413-Original-NukeYKT") {
		// nothing
	} else {
		throw MSXException("Unknown YM2413 core: '", coreType, "'.");
	}
	ar.endTag("ym2413");
}

// version 1: initial version
// version 2: added 'latch'
// version 3: The chip emulation (the former 'NukeYKT core') is now part of
//            this class, it's no longer stored in a nested "ym2413" tag. The
//            other cores are removed, see serializeLegacy().
template<typename Archive>
void YM2413::serialize(Archive& ar, unsigned version)
{
	if (ar.versionAtLeast(version, 3)) {
		serializeChip(ar, version);
	} else {
		assert(Archive::IS_LOADER);
		serializeLegacy(ar);
		if (version >= 2) {
			// The value in the core can be older than this
			// one (or even missing).
			ar.serialize("latch", latch);
		}
	}
}
INSTANTIATE_SERIALIZE_METHODS(YM2413);

} // namespace openmsx
