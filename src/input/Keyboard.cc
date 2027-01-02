#include "Keyboard.hh"

#include "CommandController.hh"
#include "CommandException.hh"
#include "DeviceConfig.hh"
#include "Event.hh"
#include "EventDistributor.hh"
#include "InputEventFactory.hh"
#include "InputEventGenerator.hh"
#include "JoystickManager.hh"
#include "MSXEventDistributor.hh"
#include "CPURegs.hh"
#include "MSXCPU.hh"
#include "MSXCPUInterface.hh"
#include "MSXMotherBoard.hh"
#include "Reactor.hh"
#include "ReverseManager.hh"
#include "SDLKey.hh"
#include "StringOp.hh"
#include "StateChange.hh"
#include "StateChangeDistributor.hh"
#include "TclArgParser.hh"
#include "TclObject.hh"
#include "UnicodeKeymap.hh"
#include "serialize.hh"
#include "serialize_meta.hh"
#include "serialize_stl.hh"

#include "enumerate.hh"
#include "one_of.hh"
#include "outer.hh"
#include "ranges.hh"
#include "static_vector.hh"
#include "stl.hh"
#include "unreachable.hh"
#include "utf8_checked.hh"
#include "utf8_unchecked.hh"
#include "xrange.hh"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <ranges>
#include <type_traits>

#if defined(_WIN32)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#ifdef _MSC_VER
#pragma comment(lib, "imm32")
#endif

#endif // _WIN32


namespace openmsx {

// How does the CAPSLOCK key behave?
#ifdef __APPLE__
// See the comments in this issue:
//    https://github.com/openMSX/openMSX/issues/1261
// Basically it means on apple:
//   when the host capslock key is pressed,       SDL sends capslock-pressed
//   when the host capslock key is released,      SDL sends nothing
//   when the host capslock key is pressed again, SDL sends capslock-released
//   when the host capslock key is released,      SDL sends nothing
static constexpr bool SANE_CAPSLOCK_BEHAVIOR = false;
#else
// We get sane capslock events from SDL:
//  when the host capslock key is pressed,  SDL sends capslock-pressed
//  when the host capslock key is released, SDL sends capslock-released
static constexpr bool SANE_CAPSLOCK_BEHAVIOR = true;
#endif


static constexpr uint8_t TRY_AGAIN = 0x80; // see pressAscii()

// How many times 'type' presses lock keys for one character (or to restore the
// locks at the end), before it gives up. On the Sega, getting from the GRAPH
// mode to the kana mode (or back) takes two times (see getLockVariable()).
static constexpr uint8_t MAX_TYPE_LOCK_TRIES = 3;

using KeyInfo = UnicodeKeymap::KeyInfo;

static constexpr array_with_enum_index<Keyboard::Matrix, std::string_view> defaultKeymapForMatrix = {
	"int", // Matrix::MSX
	"svi", // Matrix::SVI
	"cvjoy", // Matrix::CVJOY
	"sega_int", // Matrix::SEGA
};

// MSX system variables: KANAST has the CODE/KANA lock in bit 7, and on the
// machines with a GRAPH lock (Philips VG 8000, VG 8010) that one in bit 6.
// CAPST is non-zero when the CAPS lock is on.
static constexpr uint16_t KANAST = 0xFCAC;
static constexpr uint8_t KANAST_CODE_BIT  = 0x80;
static constexpr uint8_t KANAST_GRAPH_BIT = 0x40;
static constexpr uint16_t CAPST = 0xFCAB;
static constexpr uint8_t CAPST_ON = 0xFF;
// Spectravideo SVI-318/328 BASIC: the CAPS lock is in bit 5 of this variable.
static constexpr uint16_t SVI_CAPS_LOCK = 0xFE38;
static constexpr uint8_t SVI_CAPS_LOCK_BIT = 0x20;
// Sega BASIC Level IIIA: the kana (ENG/DIER'S) and GRAPH modes. They exclude
// each other: pressing kana in GRAPH mode turns both off, and pressing both
// keys together acts like kana alone.
static constexpr uint16_t SEGA_LOCKS = 0x9484;
static constexpr uint8_t SEGA_KANA_BIT  = 0x01;
static constexpr uint8_t SEGA_GRAPH_BIT = 0x02;

// Where the BIOS keeps the state of a lock: the address of its variable (0 if
// there's none, then the lock is only counted in 'locksOn') and the bit(s) for
// that lock in it. Only its interrupt routine changes it, when its keyboard
// scan sees a new press of that key. A press may also change other bits than
// the lock's own (changeMask), that also shows that the BIOS handled it.
struct LockVariable {
	uint16_t address = 0;
	uint8_t bit = 0;
	uint8_t changeMask = 0;
};
static constexpr LockVariable getLockVariable(
	Keyboard::Matrix matrix, KeyInfo::Modifier modifier)
{
	using enum KeyInfo::Modifier;
	switch (matrix) {
	case Keyboard::Matrix::MSX:
		switch (modifier) {
		case CODE:  return {KANAST, KANAST_CODE_BIT,  KANAST_CODE_BIT};
		case GRAPH: return {KANAST, KANAST_GRAPH_BIT, KANAST_GRAPH_BIT};
		case CAPS:  return {CAPST,  CAPST_ON,         CAPST_ON};
		default:    return {};
		}
	case Keyboard::Matrix::SVI:
		switch (modifier) {
		case CAPS:  return {SVI_CAPS_LOCK, SVI_CAPS_LOCK_BIT, SVI_CAPS_LOCK_BIT};
		default:    return {};
		}
	case Keyboard::Matrix::SEGA:
		switch (modifier) {
		case CODE:  return {SEGA_LOCKS, SEGA_KANA_BIT,  SEGA_KANA_BIT | SEGA_GRAPH_BIT};
		case GRAPH: return {SEGA_LOCKS, SEGA_GRAPH_BIT, SEGA_KANA_BIT | SEGA_GRAPH_BIT};
		default:    return {};
		}
	default:
		return {};
	}
}

// How long 'type' must at least keep a lock key pressed, so that the BIOS has
// handled it when 'type' looks at the lock states again (at the default speed
// it already presses keys long enough on MSX and SVI). Then 'type' releases it
// in a step of its own, so that the BIOS sees the release before the lock key
// is pressed again (on the Sega it sometimes has to be pressed twice).
// Sega BASIC Level IIIA toggles the lock at most 74 ms after a press.
static constexpr auto SEGA_TYPE_LOCK_HOLD = EmuDuration::msec(80);
static constexpr EmuDuration getTypeLockHold(Keyboard::Matrix matrix)
{
	return (matrix == Keyboard::Matrix::SEGA) ? SEGA_TYPE_LOCK_HOLD
	                                          : EmuDuration::zero();
}

// The names of the modifier keys in the keyboard_info files, per computer
// family, in the order of KeyInfo::Modifier (SHIFT, CTRL, GRAPH, CAPS, CODE).
// The first name that the keyboard of the machine has, gives the position.
// (The key with the CODE function has another key cap per region.)
using ModifierNames = array_with_enum_index<UnicodeKeymap::KeyInfo::Modifier, static_vector<MsxKeyName, 3>>;
static constexpr array_with_enum_index<Keyboard::Matrix, ModifierNames> modifierNamesForMatrix = {
	ModifierNames{ // Matrix::MSX
		static_vector<MsxKeyName, 3>{MsxKeyName::SHIFT},
		static_vector<MsxKeyName, 3>{MsxKeyName::CTRL},
		static_vector<MsxKeyName, 3>{MsxKeyName::GRAPH},
		static_vector<MsxKeyName, 3>{MsxKeyName::CAPSLOCK},
		static_vector<MsxKeyName, 3>{MsxKeyName::CODE, MsxKeyName::KANA, MsxKeyName::RUS},
	},
	ModifierNames{ // Matrix::SVI
		static_vector<MsxKeyName, 3>{MsxKeyName::SHIFT},
		static_vector<MsxKeyName, 3>{MsxKeyName::CTRL},
		static_vector<MsxKeyName, 3>{MsxKeyName::LGRAPH},
		static_vector<MsxKeyName, 3>{MsxKeyName::CAPSLOCK},
		static_vector<MsxKeyName, 3>{MsxKeyName::RGRAPH},
	},
	ModifierNames{ // Matrix::CVJOY (no keyboard)
	},
	ModifierNames{ // Matrix::SEGA
		static_vector<MsxKeyName, 3>{MsxKeyName::SHIFT},
		static_vector<MsxKeyName, 3>{MsxKeyName::CTRL},
		static_vector<MsxKeyName, 3>{MsxKeyName::GRAPH},
		static_vector<MsxKeyName, 3>{}, // no CAPS key
		static_vector<MsxKeyName, 3>{MsxKeyName::ENG_DIER_S, MsxKeyName::KANA},
	},
};

/** Keyboard bindings ****************************************/

// The built-in host keys of the character keys (letters, digits, symbols and
// space), by matrix position. The other MSX keys are in the default value of
// the key mapping setting, see the DefaultKeyMapping tables below.
// - hostKeyCodes (KEY mode, and CHARACTER mode for host keys that don't type a
//   character): the position of a keycode on an international keyboard of the
//   computer family. A character key of this MSX with the same character on
//   its keycap comes first (see adaptToKeymap()), so these positions are used
//   for the characters that this MSX doesn't have on a keycap, and for the few
//   keycodes that aren't characters (e.g. Right CTRL, the Sega keypad).
// - hostScanCodes (POSITIONAL mode): a host key at a place on a US keyboard
//   presses the key at the same place.
struct MsxKeyScanMapping {
	KeyMatrixPosition msx;
	std::array<SDL_Keycode, 3> hostKeyCodes;
	std::array<SDL_Scancode, 3> hostScanCodes;
};

template<typename Proj>
static constexpr size_t count(std::span<const MsxKeyScanMapping> mapping, Proj proj)
{
	using Array = std::remove_cvref_t<decltype(std::invoke(proj, mapping[0]))>;
	using Code = typename Array::value_type;

	size_t result = 0;
	for (const auto& m : mapping) {
		for (const auto& c : std::invoke(proj, m)) {
			if (c != Code{}) ++result;
		}
	}
	return result;
}

template<typename GetMapping>
static constexpr auto extractKeyCodeMapping(GetMapping getMapping)
{
	constexpr auto mapping = getMapping();
	constexpr size_t N = count(mapping, &MsxKeyScanMapping::hostKeyCodes);
	std::array<KeyCodeMsxMapping, N> result;
	size_t i = 0;
	for (const auto& m : mapping) {
		for (const auto& k : m.hostKeyCodes) {
			if (k != SDLK_UNKNOWN) {
				result[i++] = {k, m.msx};
			}
		}
	}
	assert(i == N);
	std::ranges::sort(result, {}, &KeyCodeMsxMapping::hostKeyCode);
	return result;
}
template<typename GetMapping>
static constexpr auto extractScanCodeMapping(GetMapping getMapping)
{
	constexpr auto mapping = getMapping();
	constexpr size_t N = count(mapping, &MsxKeyScanMapping::hostScanCodes);
	std::array<ScanCodeMsxMapping, N> result;
	size_t i = 0;
	for (const auto& m : mapping) {
		for (const auto& k : m.hostScanCodes) {
			if (k != SDL_SCANCODE_UNKNOWN) {
				result[i++] = {k, m.msx};
			}
		}
	}
	assert(i == N);
	std::ranges::sort(result, {}, &ScanCodeMsxMapping::hostScanCode);
	return result;
}
static constexpr auto getMSXMapping()
{
	using M = MsxKeyScanMapping;
	using P = KeyMatrixPosition;
	using K = std::array<SDL_Keycode, 3>;
	using S = std::array<SDL_Scancode, 3>;
	std::array mapping = {
		M{P{0x00}, K{SDLK_0},           S{SDL_SCANCODE_0}},
		M{P{0x01}, K{SDLK_1},           S{SDL_SCANCODE_1}},
		M{P{0x02}, K{SDLK_2},           S{SDL_SCANCODE_2}},
		M{P{0x03}, K{SDLK_3},           S{SDL_SCANCODE_3}},
		M{P{0x04}, K{SDLK_4},           S{SDL_SCANCODE_4}},
		M{P{0x05}, K{SDLK_5},           S{SDL_SCANCODE_5}},
		M{P{0x06}, K{SDLK_6},           S{SDL_SCANCODE_6}},
		M{P{0x07}, K{SDLK_7},           S{SDL_SCANCODE_7}},

		M{P{0x10}, K{SDLK_8},           S{SDL_SCANCODE_8}},
		M{P{0x11}, K{SDLK_9},           S{SDL_SCANCODE_9}},
		M{P{0x12}, K{SDLK_MINUS},       S{SDL_SCANCODE_MINUS}},
		M{P{0x13}, K{SDLK_EQUALS},      S{SDL_SCANCODE_EQUALS}},
		M{P{0x14}, K{SDLK_BACKSLASH},   S{SDL_SCANCODE_BACKSLASH, SDL_SCANCODE_INTERNATIONAL3}}, // on Japanese keyboard, the YEN = SDL_SCANCODE_INTERNATIONAL3, but RIGHTBRACKET = SDL_SCANCODE_BACKSLASH
		M{P{0x15}, K{SDLK_LEFTBRACKET}, S{SDL_SCANCODE_LEFTBRACKET}},
		M{P{0x16}, K{SDLK_RIGHTBRACKET},S{SDL_SCANCODE_RIGHTBRACKET}},
		M{P{0x17}, K{SDLK_SEMICOLON},   S{SDL_SCANCODE_SEMICOLON}},

		M{P{0x20}, K{SDLK_APOSTROPHE},  S{SDL_SCANCODE_APOSTROPHE}},
		M{P{0x21}, K{SDLK_GRAVE},       S{SDL_SCANCODE_GRAVE}},
		M{P{0x22}, K{SDLK_COMMA},       S{SDL_SCANCODE_COMMA}},
		M{P{0x23}, K{SDLK_PERIOD},      S{SDL_SCANCODE_PERIOD}},
		M{P{0x24}, K{SDLK_SLASH},       S{SDL_SCANCODE_SLASH}},
		// Right CTRL: a stand-in for the key at this place (right of '/'),
		// which e.g. a US keyboard doesn't have. It can't be removed: on MSX
		// keyboards without a dead key here (e.g. Japanese, Korean, Russian,
		// Brazilian) it's the only host key for this key in KEY and
		// POSITIONAL mode on such a host keyboard. On MSX keyboards with a
		// dead key here, the key mapping maps Right CTRL to DEADKEY1, so this
		// entry only matters if that mapping is removed.
		// INTERNATIONAL1: the key left of the right SHIFT on a Japanese
		// keyboard ('\', '_' and kana 'ろ' ('ro') on its keycap).
		M{P{0x25}, K{SDLK_RCTRL},       S{SDL_SCANCODE_RCTRL, SDL_SCANCODE_INTERNATIONAL1}},
		M{P{0x26}, K{SDLK_A},           S{SDL_SCANCODE_A}},
		M{P{0x27}, K{SDLK_B},           S{SDL_SCANCODE_B}},

		M{P{0x30}, K{SDLK_C},           S{SDL_SCANCODE_C}},
		M{P{0x31}, K{SDLK_D},           S{SDL_SCANCODE_D}},
		M{P{0x32}, K{SDLK_E},           S{SDL_SCANCODE_E}},
		M{P{0x33}, K{SDLK_F},           S{SDL_SCANCODE_F}},
		M{P{0x34}, K{SDLK_G},           S{SDL_SCANCODE_G}},
		M{P{0x35}, K{SDLK_H},           S{SDL_SCANCODE_H}},
		M{P{0x36}, K{SDLK_I},           S{SDL_SCANCODE_I}},
		M{P{0x37}, K{SDLK_J},           S{SDL_SCANCODE_J}},

		M{P{0x40}, K{SDLK_K},           S{SDL_SCANCODE_K}},
		M{P{0x41}, K{SDLK_L},           S{SDL_SCANCODE_L}},
		M{P{0x42}, K{SDLK_M},           S{SDL_SCANCODE_M}},
		M{P{0x43}, K{SDLK_N},           S{SDL_SCANCODE_N}},
		M{P{0x44}, K{SDLK_O},           S{SDL_SCANCODE_O}},
		M{P{0x45}, K{SDLK_P},           S{SDL_SCANCODE_P}},
		M{P{0x46}, K{SDLK_Q},           S{SDL_SCANCODE_Q}},
		M{P{0x47}, K{SDLK_R},           S{SDL_SCANCODE_R}},

		M{P{0x50}, K{SDLK_S},           S{SDL_SCANCODE_S}},
		M{P{0x51}, K{SDLK_T},           S{SDL_SCANCODE_T}},
		M{P{0x52}, K{SDLK_U},           S{SDL_SCANCODE_U}},
		M{P{0x53}, K{SDLK_V},           S{SDL_SCANCODE_V}},
		M{P{0x54}, K{SDLK_W},           S{SDL_SCANCODE_W}},
		M{P{0x55}, K{SDLK_X},           S{SDL_SCANCODE_X}},
		M{P{0x56}, K{SDLK_Y},           S{SDL_SCANCODE_Y}},
		M{P{0x57}, K{SDLK_Z},           S{SDL_SCANCODE_Z}},

		M{P{0x80}, K{SDLK_SPACE},       S{SDL_SCANCODE_SPACE}},
	};
	return mapping;
}

static constexpr auto getSVIMapping()
{
	using M = MsxKeyScanMapping;
	using P = KeyMatrixPosition;
	using K = std::array<SDL_Keycode, 3>;
	using S = std::array<SDL_Scancode, 3>;
	std::array mapping = {
		M{P{0x00}, K{SDLK_0},           S{SDL_SCANCODE_0}},
		M{P{0x01}, K{SDLK_1},           S{SDL_SCANCODE_1}},
		M{P{0x02}, K{SDLK_2},           S{SDL_SCANCODE_2}},
		M{P{0x03}, K{SDLK_3},           S{SDL_SCANCODE_3}},
		M{P{0x04}, K{SDLK_4},           S{SDL_SCANCODE_4}},
		M{P{0x05}, K{SDLK_5},           S{SDL_SCANCODE_5}},
		M{P{0x06}, K{SDLK_6},           S{SDL_SCANCODE_6}},
		M{P{0x07}, K{SDLK_7},           S{SDL_SCANCODE_7}},

		M{P{0x10}, K{SDLK_8},           S{SDL_SCANCODE_8}},
		M{P{0x11}, K{SDLK_9},           S{SDL_SCANCODE_9}},
		M{P{0x12}, K{SDLK_SEMICOLON},   S{SDL_SCANCODE_SEMICOLON}},
		M{P{0x13}, K{SDLK_APOSTROPHE},  S{SDL_SCANCODE_APOSTROPHE}},
		M{P{0x14}, K{SDLK_COMMA},       S{SDL_SCANCODE_COMMA}},
		M{P{0x15}, K{SDLK_EQUALS},      S{SDL_SCANCODE_EQUALS}},
		M{P{0x16}, K{SDLK_PERIOD},      S{SDL_SCANCODE_PERIOD}},
		M{P{0x17}, K{SDLK_SLASH},       S{SDL_SCANCODE_SLASH}},

		M{P{0x20}, K{SDLK_MINUS},       S{SDL_SCANCODE_MINUS}},
		M{P{0x21}, K{SDLK_A},           S{SDL_SCANCODE_A}},
		M{P{0x22}, K{SDLK_B},           S{SDL_SCANCODE_B}},
		M{P{0x23}, K{SDLK_C},           S{SDL_SCANCODE_C}},
		M{P{0x24}, K{SDLK_D},           S{SDL_SCANCODE_D}},
		M{P{0x25}, K{SDLK_E},           S{SDL_SCANCODE_E}},
		M{P{0x26}, K{SDLK_F},           S{SDL_SCANCODE_F}},
		M{P{0x27}, K{SDLK_G},           S{SDL_SCANCODE_G}},

		M{P{0x30}, K{SDLK_H},           S{SDL_SCANCODE_H}},
		M{P{0x31}, K{SDLK_I},           S{SDL_SCANCODE_I}},
		M{P{0x32}, K{SDLK_J},           S{SDL_SCANCODE_J}},
		M{P{0x33}, K{SDLK_K},           S{SDL_SCANCODE_K}},
		M{P{0x34}, K{SDLK_L},           S{SDL_SCANCODE_L}},
		M{P{0x35}, K{SDLK_M},           S{SDL_SCANCODE_M}},
		M{P{0x36}, K{SDLK_N},           S{SDL_SCANCODE_N}},
		M{P{0x37}, K{SDLK_O},           S{SDL_SCANCODE_O}},

		M{P{0x40}, K{SDLK_P},           S{SDL_SCANCODE_P}},
		M{P{0x41}, K{SDLK_Q},           S{SDL_SCANCODE_Q}},
		M{P{0x42}, K{SDLK_R},           S{SDL_SCANCODE_R}},
		M{P{0x43}, K{SDLK_S},           S{SDL_SCANCODE_S}},
		M{P{0x44}, K{SDLK_T},           S{SDL_SCANCODE_T}},
		M{P{0x45}, K{SDLK_U},           S{SDL_SCANCODE_U}},
		M{P{0x46}, K{SDLK_V},           S{SDL_SCANCODE_V}},
		M{P{0x47}, K{SDLK_W},           S{SDL_SCANCODE_W}},

		M{P{0x50}, K{SDLK_X},           S{SDL_SCANCODE_X}},
		M{P{0x51}, K{SDLK_Y},           S{SDL_SCANCODE_Y}},
		M{P{0x52}, K{SDLK_Z},           S{SDL_SCANCODE_Z}},
		M{P{0x53}, K{SDLK_LEFTBRACKET}, S{SDL_SCANCODE_LEFTBRACKET}},
		M{P{0x54}, K{SDLK_BACKSLASH},   S{SDL_SCANCODE_BACKSLASH}},
		M{P{0x55}, K{SDLK_RIGHTBRACKET},S{SDL_SCANCODE_RIGHTBRACKET}},

		M{P{0x80}, K{SDLK_SPACE},       S{SDL_SCANCODE_SPACE}},
	};
	return mapping;
}

static constexpr auto getCvJoyMapping()
{
	// ColecoVision Joystick "Matrix"
	//
	// The hardware consists of 2 controllers that each have 2 triggers
	// and a 12-key keypad. They're not actually connected in a matrix,
	// but a ghosting-free matrix is the easiest way to model it in openMSX.
	//
	// row/bit  7     6     5     4     3     2     1     0
	//       +-----+-----+-----+-----+-----+-----+-----+-----+
	//   0   |TRIGB|TRIGA|     |     |LEFT |DOWN |RIGHT| UP  |  controller 1
	//   1   |TRIGB|TRIGA|     |     |LEFT |DOWN |RIGHT| UP  |  controller 2
	//   2   |  7  |  6  |  5  |  4  |  3  |  2  |  1  |  0  |  controller 1
	//   3   |     |     |     |     |  #  |  *  |  9  |  8  |  controller 1
	//   4   |  7  |  6  |  5  |  4  |  3  |  2  |  1  |  0  |  controller 2
	//   5   |     |     |     |     |  #  |  *  |  9  |  8  |  controller 2
	//       +-----+-----+-----+-----+-----+-----+-----+-----+
	using M = MsxKeyScanMapping;
	using P = KeyMatrixPosition;
	using K = std::array<SDL_Keycode, 3>;
	using S = std::array<SDL_Scancode, 3>;
	std::array mapping = {
		M{P{0x00}, K{SDLK_UP},      S{SDL_SCANCODE_UP}},
		M{P{0x01}, K{SDLK_RIGHT},   S{SDL_SCANCODE_RIGHT}},
		M{P{0x02}, K{SDLK_DOWN},    S{SDL_SCANCODE_DOWN}},
		M{P{0x03}, K{SDLK_LEFT},    S{SDL_SCANCODE_LEFT}},
		M{P{0x06}, K{SDLK_SPACE,        SDLK_RCTRL},
		           S{SDL_SCANCODE_SPACE, SDL_SCANCODE_RCTRL}},
		M{P{0x07}, K{SDLK_RSHIFT,         SDLK_RALT,         SDLK_LALT},
		           S{SDL_SCANCODE_RSHIFT, SDL_SCANCODE_RALT, SDL_SCANCODE_LALT}},

		M{P{0x10}, K{SDLK_W},       S{SDL_SCANCODE_W}},
		M{P{0x11}, K{SDLK_D},       S{SDL_SCANCODE_D}},
		M{P{0x12}, K{SDLK_S},       S{SDL_SCANCODE_S}},
		M{P{0x13}, K{SDLK_A},       S{SDL_SCANCODE_A}},
		M{P{0x16}, K{SDLK_LCTRL},   S{SDL_SCANCODE_LCTRL}},
		M{P{0x17}, K{SDLK_LSHIFT},  S{SDL_SCANCODE_LSHIFT}},

		M{P{0x20}, K{SDLK_0, SDLK_KP_0},       S{SDL_SCANCODE_0}},
		M{P{0x21}, K{SDLK_1, SDLK_KP_1},       S{SDL_SCANCODE_1}},
		M{P{0x22}, K{SDLK_2, SDLK_KP_2},       S{SDL_SCANCODE_2}},
		M{P{0x23}, K{SDLK_3, SDLK_KP_3},       S{SDL_SCANCODE_3}},
		M{P{0x24}, K{SDLK_4, SDLK_KP_4},       S{SDL_SCANCODE_4}},
		M{P{0x25}, K{SDLK_5, SDLK_KP_5},       S{SDL_SCANCODE_5}},
		M{P{0x26}, K{SDLK_6, SDLK_KP_6}, S{SDL_SCANCODE_6}},
		M{P{0x27}, K{SDLK_7, SDLK_KP_7}, S{SDL_SCANCODE_7}},

		M{P{0x30}, K{SDLK_8, SDLK_KP_8}, S{SDL_SCANCODE_8}},
		M{P{0x31}, K{SDLK_9, SDLK_KP_9}, S{SDL_SCANCODE_9}},
		M{P{0x32}, K{SDLK_MINUS,         SDLK_KP_MULTIPLY,         SDLK_KP_MINUS},
		           S{SDL_SCANCODE_MINUS, SDL_SCANCODE_KP_MULTIPLY, SDL_SCANCODE_KP_MINUS}}, // *
		M{P{0x33}, K{SDLK_EQUALS,         SDLK_KP_DIVIDE,         SDLK_KP_PLUS},
		           S{SDL_SCANCODE_EQUALS, SDL_SCANCODE_KP_DIVIDE, SDL_SCANCODE_KP_PLUS}},// #

		M{P{0x40}, K{SDLK_U},       S{SDL_SCANCODE_U}}, // 0
		M{P{0x41}, K{SDLK_V},       S{SDL_SCANCODE_V}}, // 1
		M{P{0x42}, K{SDLK_B},       S{SDL_SCANCODE_B}}, // 2
		M{P{0x43}, K{SDLK_N},       S{SDL_SCANCODE_N}}, // 3
		M{P{0x44}, K{SDLK_F},       S{SDL_SCANCODE_F}}, // 4
		M{P{0x45}, K{SDLK_G},       S{SDL_SCANCODE_G}}, // 5
		M{P{0x46}, K{SDLK_H},       S{SDL_SCANCODE_H}}, // 6
		M{P{0x47}, K{SDLK_R},       S{SDL_SCANCODE_R}}, // 7

		M{P{0x50}, K{SDLK_T},       S{SDL_SCANCODE_T}}, // 8
		M{P{0x51}, K{SDLK_Y},       S{SDL_SCANCODE_Y}}, // 9
		M{P{0x52}, K{SDLK_J},       S{SDL_SCANCODE_J}}, // *
		M{P{0x53}, K{SDLK_M},       S{SDL_SCANCODE_M}}, // #
	};
	return mapping;
}

static constexpr auto getSegaMapping()
{
	using M = MsxKeyScanMapping;
	using P = KeyMatrixPosition;
	using K = std::array<SDL_Keycode, 3>;
	using S = std::array<SDL_Scancode, 3>;
	std::array mapping = {
		M{P{0x00}, K{SDLK_1,         SDLK_KP_1},
		           S{SDL_SCANCODE_1, SDL_SCANCODE_KP_1}},
		M{P{0x01}, K{SDLK_Q},           S{SDL_SCANCODE_Q}},
		M{P{0x02}, K{SDLK_A},           S{SDL_SCANCODE_A}},
		M{P{0x03}, K{SDLK_Z},           S{SDL_SCANCODE_Z}},
		M{P{0x05}, K{SDLK_COMMA},       S{SDL_SCANCODE_COMMA}},
		M{P{0x06}, K{SDLK_K},           S{SDL_SCANCODE_K}},
		M{P{0x07}, K{SDLK_I},           S{SDL_SCANCODE_I}},

		M{P{0x10}, K{SDLK_2,         SDLK_KP_2},
		          S{SDL_SCANCODE_2, SDL_SCANCODE_KP_2}},
		M{P{0x11}, K{SDLK_W},           S{SDL_SCANCODE_W}},
		M{P{0x12}, K{SDLK_S},           S{SDL_SCANCODE_S}},
		M{P{0x13}, K{SDLK_X},           S{SDL_SCANCODE_X}},
		M{P{0x14}, K{SDLK_SPACE},       S{SDL_SCANCODE_SPACE}},
		M{P{0x15}, K{SDLK_PERIOD,         SDLK_KP_PERIOD},
		           S{SDL_SCANCODE_PERIOD, SDL_SCANCODE_KP_PERIOD}},
		M{P{0x16}, K{SDLK_L},           S{SDL_SCANCODE_L}},
		M{P{0x17}, K{SDLK_O},           S{SDL_SCANCODE_O}},

		M{P{0x20}, K{SDLK_3,         SDLK_KP_3},
		           S{SDL_SCANCODE_3, SDL_SCANCODE_KP_3}},
		M{P{0x21}, K{SDLK_E},           S{SDL_SCANCODE_E}},
		M{P{0x22}, K{SDLK_D},           S{SDL_SCANCODE_D}},
		M{P{0x23}, K{SDLK_C},           S{SDL_SCANCODE_C}},
		M{P{0x25}, K{SDLK_SLASH,         SDLK_KP_DIVIDE},
		           S{SDL_SCANCODE_SLASH, SDL_SCANCODE_KP_DIVIDE}},
		M{P{0x26}, K{SDLK_SEMICOLON,         SDLK_KP_PLUS},
		           S{SDL_SCANCODE_SEMICOLON, SDL_SCANCODE_KP_PLUS}},
		M{P{0x27}, K{SDLK_P},           S{SDL_SCANCODE_P}},

		M{P{0x30}, K{SDLK_4,         SDLK_KP_4},
		           S{SDL_SCANCODE_4, SDL_SCANCODE_KP_4}},
		M{P{0x31}, K{SDLK_R},           S{SDL_SCANCODE_R}},
		M{P{0x32}, K{SDLK_F},           S{SDL_SCANCODE_F}},
		M{P{0x33}, K{SDLK_V},           S{SDL_SCANCODE_V}},
		M{P{0x36}, K{SDLK_APOSTROPHE,         SDLK_KP_MULTIPLY},
		           S{SDL_SCANCODE_APOSTROPHE, SDL_SCANCODE_KP_MULTIPLY}}, // :
		M{P{0x37}, K{SDLK_GRAVE},       S{SDL_SCANCODE_GRAVE}},      // @

		M{P{0x40}, K{SDLK_5,         SDLK_KP_5},
		           S{SDL_SCANCODE_5, SDL_SCANCODE_KP_5}},
		M{P{0x41}, K{SDLK_T},           S{SDL_SCANCODE_T}},
		M{P{0x42}, K{SDLK_G},           S{SDL_SCANCODE_G}},
		M{P{0x43}, K{SDLK_B},           S{SDL_SCANCODE_B}},
		// nothing on 0x44
		M{P{0x46}, K{SDLK_RIGHTBRACKET},S{SDL_SCANCODE_RIGHTBRACKET}},
		M{P{0x47}, K{SDLK_LEFTBRACKET}, S{SDL_SCANCODE_LEFTBRACKET}},

		M{P{0x50}, K{SDLK_6,         SDLK_KP_6},
		           S{SDL_SCANCODE_6, SDL_SCANCODE_KP_6}},
		M{P{0x51}, K{SDLK_Y},           S{SDL_SCANCODE_Y}},
		M{P{0x52}, K{SDLK_H},           S{SDL_SCANCODE_H}},
		M{P{0x53}, K{SDLK_N},           S{SDL_SCANCODE_N}},
		// nothing on 0x54
		//P{ not}hing on 0x57

		M{P{0x60}, K{SDLK_7,         SDLK_KP_7},
		           S{SDL_SCANCODE_7, SDL_SCANCODE_KP_7}},
		M{P{0x61}, K{SDLK_U},           S{SDL_SCANCODE_U}},
		M{P{0x62}, K{SDLK_J},           S{SDL_SCANCODE_J}},
		M{P{0x63}, K{SDLK_M},           S{SDL_SCANCODE_M}},
		// nothing on 0x64
		// nothing on 0x67

		M{P{0x70}, K{SDLK_8,         SDLK_KP_8},
		           S{SDL_SCANCODE_8, SDL_SCANCODE_KP_8}},
		M{P{0x80}, K{SDLK_9,         SDLK_KP_9},
		           S{SDL_SCANCODE_9, SDL_SCANCODE_KP_9}},
		M{P{0x90}, K{SDLK_0,         SDLK_KP_0},
		           S{SDL_SCANCODE_0, SDL_SCANCODE_KP_0}},
		M{P{0xA0}, K{SDLK_MINUS,         SDLK_KP_MINUS},
		           S{SDL_SCANCODE_MINUS, SDL_SCANCODE_KP_MINUS}},
		M{P{0xB0}, K{SDLK_EQUALS},      S{SDL_SCANCODE_EQUALS}}, // ^

		M{P{0xC0}, K{SDLK_BACKSLASH},   S{SDL_SCANCODE_BACKSLASH}}, // cur
	};
	return mapping;
}

static constexpr auto msxKeyCodeMapping      = extractKeyCodeMapping   ([] { return getMSXMapping(); });
static constexpr auto msxScanCodeMapping     = extractScanCodeMapping  ([] { return getMSXMapping(); });
static constexpr auto sviKeyCodeMapping      = extractKeyCodeMapping   ([] { return getSVIMapping(); });
static constexpr auto sviScanCodeMapping     = extractScanCodeMapping  ([] { return getSVIMapping(); });
static constexpr auto cvJoyKeyCodeMapping    = extractKeyCodeMapping   ([] { return getCvJoyMapping(); });
static constexpr auto cvJoyScanCodeMapping   = extractScanCodeMapping  ([] { return getCvJoyMapping(); });
static constexpr auto segaKeyCodeMapping     = extractKeyCodeMapping   ([] { return getSegaMapping(); });
static constexpr auto segaScanCodeMapping    = extractScanCodeMapping  ([] { return getSegaMapping(); });

static constexpr array_with_enum_index<Keyboard::Matrix, std::span<const KeyCodeMsxMapping>> defaultKeyCodeMappings = {
	msxKeyCodeMapping,
	sviKeyCodeMapping,
	cvJoyKeyCodeMapping,
	segaKeyCodeMapping,
};
static constexpr array_with_enum_index<Keyboard::Matrix, std::span<const ScanCodeMsxMapping>> defaultScanCodeMappings = {
	msxScanCodeMapping,
	sviScanCodeMapping,
	cvJoyScanCodeMapping,
	segaScanCodeMapping,
};

// The default value of the kbd_key_mapping_<family> setting: the host keys of
// the MSX keys that have the same name on all keyboards of a computer family
// (all keys except the character keys: letters, digits, symbols and space,
// which are in the tables above, by matrix position). A name that the machine
// doesn't have is ignored.
struct DefaultKeyMapping {
	MsxKeyName machineKeyName;
	std::array<SDL_Keycode, 2> defaultHostKeys;
};
static constexpr auto msxDefaultKeyMapping = std::to_array<DefaultKeyMapping>({
	{MsxKeyName::SHIFT,           {SDLK_LSHIFT, SDLK_RSHIFT}},
	{MsxKeyName::CTRL,            {SDLK_LCTRL}},
	{MsxKeyName::GRAPH,           {SDLK_LALT}},
	{MsxKeyName::CAPSLOCK,        {SDLK_CAPSLOCK}},
	{MsxKeyName::CODE,            {SDLK_RALT}},
	{MsxKeyName::KANA,            {SDLK_RALT}},
	{MsxKeyName::RUS,             {SDLK_RALT}},
	{MsxKeyName::F1,              {SDLK_F1}},
	{MsxKeyName::F2,              {SDLK_F2}},
	{MsxKeyName::F3,              {SDLK_F3}},
	{MsxKeyName::F4,              {SDLK_F4}},
	{MsxKeyName::F5,              {SDLK_F5}},
	{MsxKeyName::ESCAPE,          {SDLK_ESCAPE}},
	{MsxKeyName::TAB,             {SDLK_TAB}},
	{MsxKeyName::STOP,            {SDLK_F8}},
	{MsxKeyName::BACKSPACE,       {SDLK_BACKSPACE}},
	{MsxKeyName::SELECT,          {SDLK_F7}},
	{MsxKeyName::RETURN,          {SDLK_RETURN}},
	{MsxKeyName::ENTER,           {SDLK_RETURN}},
	{MsxKeyName::HOME,            {SDLK_HOME}},
	{MsxKeyName::INSERT,          {SDLK_INSERT}},
	{MsxKeyName::DELETE_KEY,      {SDLK_DELETE}},
	{MsxKeyName::LEFT,            {SDLK_LEFT}},
	{MsxKeyName::UP,              {SDLK_UP}},
	{MsxKeyName::DOWN,            {SDLK_DOWN}},
	{MsxKeyName::RIGHT,           {SDLK_RIGHT}},
	{MsxKeyName::NUMPAD_0,        {SDLK_KP_0}},
	{MsxKeyName::NUMPAD_1,        {SDLK_KP_1}},
	{MsxKeyName::NUMPAD_2,        {SDLK_KP_2}},
	{MsxKeyName::NUMPAD_3,        {SDLK_KP_3}},
	{MsxKeyName::NUMPAD_4,        {SDLK_KP_4}},
	{MsxKeyName::NUMPAD_5,        {SDLK_KP_5}},
	{MsxKeyName::NUMPAD_6,        {SDLK_KP_6}},
	{MsxKeyName::NUMPAD_7,        {SDLK_KP_7}},
	{MsxKeyName::NUMPAD_8,        {SDLK_KP_8}},
	{MsxKeyName::NUMPAD_9,        {SDLK_KP_9}},
	{MsxKeyName::NUMPAD_ASTERISK, {SDLK_KP_MULTIPLY}},
	{MsxKeyName::NUMPAD_PLUS,     {SDLK_KP_PLUS}},
	{MsxKeyName::NUMPAD_SLASH,    {SDLK_KP_DIVIDE}},
	{MsxKeyName::NUMPAD_MINUS,    {SDLK_KP_MINUS}},
	// The host keypad Enter presses the keypad comma (MSX keypads have no
	// Enter key), or the keypad Enter of the Frael Bruc 100 (that has no
	// keypad comma). A keyboard with both keys would get both pressed.
	{MsxKeyName::NUMPAD_COMMA,    {SDLK_KP_COMMA, SDLK_KP_ENTER}},
	{MsxKeyName::NUMPAD_ENTER,    {SDLK_KP_ENTER}},
	{MsxKeyName::NUMPAD_PERIOD,   {SDLK_KP_PERIOD}},
	{MsxKeyName::NUMPAD_EQUALS,   {SDLK_KP_EQUALS}},
	{MsxKeyName::CANCEL,          {SDLK_LGUI}},
	{MsxKeyName::EXECUTE,         {SDLK_RGUI}},
	{MsxKeyName::DEADKEY1,        {SDLK_RCTRL}},
	{MsxKeyName::DEADKEY2,        {SDLK_PAGEUP}},
	{MsxKeyName::DEADKEY3,        {SDLK_PAGEDOWN}},
});
static constexpr auto sviDefaultKeyMapping = std::to_array<DefaultKeyMapping>({
	{MsxKeyName::SHIFT,           {SDLK_LSHIFT, SDLK_RSHIFT}},
	{MsxKeyName::CTRL,            {SDLK_LCTRL}},
	{MsxKeyName::LGRAPH,          {SDLK_LALT}},
	{MsxKeyName::RGRAPH,          {SDLK_RALT}},
	{MsxKeyName::CAPSLOCK,        {SDLK_CAPSLOCK}},
	{MsxKeyName::F1,              {SDLK_F1}},
	{MsxKeyName::F2,              {SDLK_F2}},
	{MsxKeyName::F3,              {SDLK_F3}},
	{MsxKeyName::F4,              {SDLK_F4}},
	{MsxKeyName::F5,              {SDLK_F5}},
	{MsxKeyName::CLS,             {SDLK_F6}},
	{MsxKeyName::ESCAPE,          {SDLK_ESCAPE}},
	{MsxKeyName::TAB,             {SDLK_TAB}},
	{MsxKeyName::STOP,            {SDLK_F8}},
	{MsxKeyName::BACKSPACE,       {SDLK_BACKSPACE}},
	{MsxKeyName::SELECT,          {SDLK_F7}},
	{MsxKeyName::PRINT,           {SDLK_PRINTSCREEN}},
	{MsxKeyName::ENTER,           {SDLK_RETURN}},
	{MsxKeyName::INSERT,          {SDLK_INSERT}},
	{MsxKeyName::DELETE_KEY,      {SDLK_DELETE}},
	{MsxKeyName::LEFT,            {SDLK_LEFT}},
	{MsxKeyName::UP,              {SDLK_UP}},
	{MsxKeyName::DOWN,            {SDLK_DOWN}},
	{MsxKeyName::RIGHT,           {SDLK_RIGHT}},
	{MsxKeyName::NUMPAD_0,        {SDLK_KP_0}},
	{MsxKeyName::NUMPAD_1,        {SDLK_KP_1}},
	{MsxKeyName::NUMPAD_2,        {SDLK_KP_2}},
	{MsxKeyName::NUMPAD_3,        {SDLK_KP_3}},
	{MsxKeyName::NUMPAD_4,        {SDLK_KP_4}},
	{MsxKeyName::NUMPAD_5,        {SDLK_KP_5}},
	{MsxKeyName::NUMPAD_6,        {SDLK_KP_6}},
	{MsxKeyName::NUMPAD_7,        {SDLK_KP_7}},
	{MsxKeyName::NUMPAD_8,        {SDLK_KP_8}},
	{MsxKeyName::NUMPAD_9,        {SDLK_KP_9}},
	{MsxKeyName::NUMPAD_ASTERISK, {SDLK_KP_MULTIPLY}},
	{MsxKeyName::NUMPAD_PLUS,     {SDLK_KP_PLUS}},
	{MsxKeyName::NUMPAD_SLASH,    {SDLK_KP_DIVIDE}},
	{MsxKeyName::NUMPAD_MINUS,    {SDLK_KP_MINUS}},
	{MsxKeyName::NUMPAD_COMMA,    {SDLK_KP_COMMA}},
	{MsxKeyName::NUMPAD_ENTER,    {SDLK_KP_ENTER}},
	{MsxKeyName::NUMPAD_PERIOD,   {SDLK_KP_PERIOD}},
});
static constexpr auto segaDefaultKeyMapping = std::to_array<DefaultKeyMapping>({
	{MsxKeyName::SHIFT,           {SDLK_LSHIFT, SDLK_RSHIFT}},
	{MsxKeyName::CTRL,            {SDLK_LCTRL}},
	{MsxKeyName::GRAPH,           {SDLK_LALT}},
	{MsxKeyName::ENG_DIER_S,      {SDLK_RALT}},
	{MsxKeyName::KANA,            {SDLK_RALT}},
	{MsxKeyName::FUNC,            {SDLK_TAB}},
	{MsxKeyName::BREAK,           {SDLK_ESCAPE, SDLK_F8}},
	{MsxKeyName::PI,              {SDLK_F7}},
	{MsxKeyName::ENTER_CR,        {SDLK_RETURN, SDLK_KP_ENTER}},
	{MsxKeyName::HOME,            {SDLK_HOME}},
	{MsxKeyName::INS,             {SDLK_INSERT}},
	{MsxKeyName::LEFT,            {SDLK_LEFT}},
	{MsxKeyName::UP,              {SDLK_UP}},
	{MsxKeyName::DOWN,            {SDLK_DOWN}},
	{MsxKeyName::RIGHT,           {SDLK_RIGHT}},
});
static constexpr array_with_enum_index<Keyboard::Matrix, std::span<const DefaultKeyMapping>> defaultKeyMappings = {
	msxDefaultKeyMapping,
	sviDefaultKeyMapping,
	std::span<const DefaultKeyMapping>{}, // the ColecoVision has no keyboard
	segaDefaultKeyMapping,
};
static constexpr array_with_enum_index<Keyboard::Matrix, std::string_view> keyMappingSettingNames = {
	"kbd_key_mapping_msx",
	"kbd_key_mapping_svi",
	"",
	"kbd_key_mapping_sega",
};
static constexpr array_with_enum_index<Keyboard::Matrix, std::string_view> keyMappingSetSettingNames = {
	"kbd_key_mapping_set_msx",
	"kbd_key_mapping_set_svi",
	"",
	"kbd_key_mapping_set_sega",
};

[[nodiscard]] static TclObject getDefaultKeyMapping(Keyboard::Matrix matrix)
{
	TclObject result(TclObject::MakeDictTag{});
	for (const auto& [name, defaultHostKeys] : defaultKeyMappings[matrix]) {
		TclObject inputs;
		for (auto keyCode : defaultHostKeys) {
			if (keyCode != SDLK_UNKNOWN) {
				inputs.addListElement(toString(BooleanKeyboard(keyCode)));
			}
		}
		result.addDictKeyValue(toString(name), inputs);
	}
	return result;
}

// The key of this MSX with the character of a host key (its keycode is that
// character) on its keycap: the key that types it without modifiers, according
// to its unicode keymap. Letters and digits may need SHIFT, they are still on
// the keycap: on Sega keyboards lower case letters need SHIFT, and on French
// and Russian keyboards the digits. Or an invalid position: then the key would
// produce a different character (e.g. '=' needs SHIFT on a Japanese MSX), or
// none.
static KeyMatrixPosition getKeyForCharacter(SDL_Keycode keyCode, const UnicodeKeymap& keymap)
{
	bool isCharacter = (' ' < keyCode) && (keyCode != 0x7F) && !(keyCode & SDLK_SCANCODE_MASK);
	if (!isCharacter) return {};
	auto keyInfo = keymap.get(keyCode);
	if (!keyInfo.isValid()) return {};
	bool isLetterOrDigit = (('a' <= keyCode) && (keyCode <= 'z')) || (('0' <= keyCode) && (keyCode <= '9'));
	uint8_t allowedMods = isLetterOrDigit ? KeyInfo::SHIFT_MASK : 0;
	return ((keyInfo.modMask & ~allowedMods) == 0) ? keyInfo.pos : KeyMatrixPosition{};
}

// The character keys (letters, digits, symbols) in the keycode tables are at
// their position on an international MSX keyboard. Move them to the key of
// this MSX that types the same character (see getKeyForCharacter()); for the
// others the fixed position is as good a guess as any.
static std::vector<KeyCodeMsxMapping> adaptToKeymap(
	std::span<const KeyCodeMsxMapping> tab, const UnicodeKeymap& keymap)
{
	std::vector<KeyCodeMsxMapping> result(tab.begin(), tab.end());
	for (auto& [keyCode, pos] : result) {
		if (auto key = getKeyForCharacter(keyCode, keymap); key.isValid()) {
			pos = key;
		}
	}
	// the keycodes didn't change, so the result is still sorted
	return result;
}

static std::string getKeyboardType(const DeviceConfig& config, Keyboard::Matrix matrix)
{
	// Machine configs without a <keyboard_type> tag (the ColecoVision, and
	// the configs in old savestates) use the default of their key matrix.
	std::string keyboardType(
		config.getChildData("keyboard_type", defaultKeymapForMatrix[matrix]));

	// Old savestates (and machine configs of users) can have <has_keypad>
	// and <has_yesno_keys> tags instead of the _numpad and _yesno suffixes
	// in the <keyboard_type> (e.g. 'jp_jis_numpad_yesno'): add the
	// suffixes for them. A missing <has_keypad> tag counts as 'false',
	// although for configs of old openMSX versions it means 'true' (only a
	// few of those configs lack the tag).
	if (config.getChildDataAsBool("has_keypad", false) &&
	    !keyboardType.contains("_numpad")) {
		keyboardType += "_numpad";
	}
	if (config.getChildDataAsBool("has_yesno_keys", false) &&
	    !keyboardType.contains("_yesno")) {
		keyboardType += "_yesno";
	}

	return keyboardType;
}

Keyboard::Keyboard(MSXMotherBoard& motherBoard,
                   Scheduler& scheduler_,
                   CommandController& commandController_,
                   EventDistributor& eventDistributor_,
                   MSXEventDistributor& msxEventDistributor_,
                   StateChangeDistributor& stateChangeDistributor_,
                   Matrix matrix_,
                   const DeviceConfig& config)
	: Schedulable(scheduler_)
	, commandController(commandController_)
	, msxEventDistributor(msxEventDistributor_)
	, stateChangeDistributor(stateChangeDistributor_)
	, eventDistributor(eventDistributor_)
	, joystickManager(motherBoard.getReactor().getInputEventGenerator().getJoystickManager())
	, scanCodeTab(defaultScanCodeMappings[matrix_])
	, keyMatrixUpCmd  (commandController, stateChangeDistributor, scheduler_)
	, keyMatrixDownCmd(commandController, stateChangeDistributor, scheduler_)
	, keyPositionCmd(commandController)
	, keyTypeCmd      (commandController, stateChangeDistributor, scheduler_)
	, msxcode2UnicodeCmd(commandController)
	, unicode2MsxcodeCmd(commandController)
	, capsLockAligner(eventDistributor, scheduler_)
#if defined(_WIN32)
	, imeManager(eventDistributor)
#endif
	, keyboardSettings(commandController)
	, msxKeyEventQueue(scheduler_, commandController.getInterpreter())
	, typeLockHold(getTypeLockHold(matrix_))
	, biosLockChecks{{
		{scheduler_, *this, matrix_, KeyInfo::Modifier::CODE, "CODE/KANA"},
		{scheduler_, *this, matrix_, KeyInfo::Modifier::GRAPH, "GRAPH"},
		{scheduler_, *this, matrix_, KeyInfo::Modifier::CAPS, "CAPS", true},
	}}
	, keybDebuggable(motherBoard)
	, keyboardInfo(getKeyboardType(config, matrix_))
	, matrixType(matrix_)
	, keyGhosting(config.getChildDataAsBool("key_ghosting", true))
	, keyGhostingSGCprotected(config.getChildDataAsBool(
		"key_ghosting_sgc_protected", true))
	, modifierIsLock(KeyInfo::CAPS_MASK
		| (config.getChildDataAsBool("code_kana_locks", false) ? KeyInfo::CODE_MASK : 0)
		| (config.getChildDataAsBool("graph_locks", false) ? KeyInfo::GRAPH_MASK : 0))
{
	for (auto [mod, keyNames] : enumerate(modifierNamesForMatrix[matrix_])) {
		for (auto keyName : keyNames) {
			if (auto pos = keyboardInfo.getMsxKeyPosition(keyName); pos.isValid()) {
				modifierPos[KeyInfo::Modifier(mod)] = pos;
				break;
			}
		}
	}

	keyCodeTab = adaptToKeymap(defaultKeyCodeMappings[matrix_], keyboardInfo.getUnicodeKeymap());

	std::ranges::fill(keyMatrix,     255);
	std::ranges::fill(cmdKeyMatrix,  255);
	std::ranges::fill(typeKeyMatrix, 255);
	std::ranges::fill(userKeyMatrix, 255);
	std::ranges::fill(hostKeyMatrix, 255);

	msxEventDistributor.registerEventListener(*this);
	stateChangeDistributor.registerListener(*this);
	// We do not listen for CONSOLE_OFF_EVENTS because rescanning the
	// keyboard can have unwanted side effects

	eventDistributor.registerEventListener(EventType::KEYMAP_CHANGED, *this);

	if (auto settingName = keyMappingSettingNames[matrix_]; !settingName.empty()) {
		auto& setting = keyMappingSetting.emplace(commandController, settingName,
			"Host inputs that press MSX keys: a dict of MSX key names (or MATRIX_<row>_<bit> "
			"for a matrix position) with a list of host inputs (the syntax of the "
			"msxjoystick<n>_config settings) for each. For the keys that have the same name on "
			"all keyboards of this computer family; the letters, digits, symbols and space have built-in "
			"host keys as well. A host input in this dict only presses the MSX keys of this "
			"dict. In CHARACTER mode, host keys that type a character keep typing it.",
			getDefaultKeyMapping(matrix_).getString());
		auto& setSetting = keyMappingSetSetting.emplace(commandController,
			keyMappingSetSettingNames[matrix_],
			"The loaded keyboard mapping set (see the keyboard_mapping command): a dict like "
			"kbd_key_mapping_<family>, of which the entries replace the ones for the same "
			"keys in there.",
			"", Setting::Save::NO);
		// Each setting checks its own value, and the mapping is made of both.
		setting.setChecker([this](TclObject& newValue) {
			checkKeyMapping(newValue);
			parseKeyMapping(newValue, keyMappingSetSetting->getValue());
		});
		setSetting.setChecker([this](TclObject& newValue) {
			checkKeyMapping(newValue);
			parseKeyMapping(keyMappingSetting->getValue(), newValue);
		});
		try {
			// (set it again: the checker checks and parses it, see above)
			setting.setValue(setting.getValue());
		} catch (MSXException&) {
			setting.setValue(setting.getDefaultValue());
		}
	}

	motherBoard.registerKeyboard(*this);
}

Keyboard::~Keyboard()
{
	auto& motherBoard = keybDebuggable.getMotherBoard();
	motherBoard.unregisterKeyboard(*this);

	eventDistributor.unregisterEventListener(EventType::KEYMAP_CHANGED, *this);

	stateChangeDistributor.unregisterListener(*this);
	msxEventDistributor.unregisterEventListener(*this);
}

const MsxChar2Unicode& Keyboard::getMsxChar2Unicode() const
{
	return keyboardInfo.getMsxChars();
}

static constexpr void doKeyGhosting(std::span<uint8_t, KeyMatrixPosition::NUM_ROWS> matrix,
                                    bool protectRow6)
{
	// This routine enables key-ghosting as seen on a real MSX
	//
	// If on a real MSX in the keyboard matrix the
	// real buttons are pressed as in the left matrix
	//           then the matrix to the
	// 10111111  right will be read by   10110101
	// 11110101  because of the simple   10110101
	// 10111101  electrical connections  10110101
	//           that are established  by
	// the closed switches
	// However, some MSX models have protection against
	// key-ghosting for SHIFT, GRAPH and CODE keys
	// On those models, SHIFT, GRAPH and CODE are
	// connected to row 6 via a diode. It prevents that
	// SHIFT, GRAPH and CODE get ghosted to another
	// row.
	bool changedSomething = false;
	do {
		changedSomething = false;
		// TODO: On Sega keyboards, ghosting should probably be done separately
		//       for rows 0..6 and 7..14, since they're connected to different
		//       PPI ports.
		for (auto i : xrange(KeyMatrixPosition::NUM_ROWS - 1)) {
			auto row1 = matrix[i];
			for (auto j : xrange(i + 1, KeyMatrixPosition::NUM_ROWS)) {
				auto row2 = matrix[j];
				if ((row1 != row2) && ((row1 | row2) != 0xff)) {
					auto rowIold = matrix[i];
					auto rowJold = matrix[j];
					// TODO: The shift/graph/code key ghosting protection
					//       implementation is only correct for MSX.
					if (protectRow6 && i == 6) {
						matrix[i] = row1 & row2;
						matrix[j] = (row1 | 0x15) & row2;
						row1 &= row2;
					} else if (protectRow6 && j == 6) {
						matrix[i] = row1 & (row2 | 0x15);
						matrix[j] = row1 & row2;
						row1 &= (row2 | 0x15);
					} else {
						// not same and some common zero's
						//  --> inherit other zero's
						uint8_t newRow = row1 & row2;
						matrix[i] = newRow;
						matrix[j] = newRow;
						row1 = newRow;
					}
					if (rowIold != matrix[i] ||
					    rowJold != matrix[j]) {
						changedSomething = true;
					}
				}
			}
		}
	} while (changedSomething);
}

std::span<const uint8_t, KeyMatrixPosition::NUM_ROWS> Keyboard::getKeys() const
{
	if (keysChanged) {
		keysChanged = false;
		if (keyTypeCmd.isActive()) {
			// The 'type' command presses keys to type characters, ghost
			// keys would add other characters (e.g. with SHIFT+GRAPH on
			// machines without ghosting protection for SHIFT/GRAPH/CODE).
			// So only the keys pressed with the keymatrix commands get
			// ghosting, the typed keys are added afterwards.
			std::ranges::copy(cmdKeyMatrix, keyMatrix.begin());
			if (keyGhosting) {
				doKeyGhosting(keyMatrix, keyGhostingSGCprotected);
			}
			for (auto row : xrange(KeyMatrixPosition::NUM_ROWS)) {
				keyMatrix[row] &= typeKeyMatrix[row];
			}
		} else {
			for (auto row : xrange(KeyMatrixPosition::NUM_ROWS)) {
				keyMatrix[row] = cmdKeyMatrix[row] & userKeyMatrix[row];
			}
			if (keyGhosting) {
				doKeyGhosting(keyMatrix, keyGhostingSGCprotected);
			}
		}
	}
	return keyMatrix;
}

void Keyboard::transferHostKeyMatrix(const Keyboard& source)
{
	// This mechanism exists to solve the following problem:
	//   - play a game where the spacebar is constantly pressed (e.g.
	//     Road Fighter)
	//   - go back in time (press the reverse hotkey) while keeping the
	//     spacebar pressed
	//   - interrupt replay by pressing the cursor keys, still while
	//     keeping spacebar pressed
	// At the moment replay is interrupted, we need to resynchronize the
	// msx keyboard with the host keyboard. In the past we assumed the host
	// keyboard had no keys pressed. But this is wrong in the above
	// scenario. Now we remember the state of the host keyboard and
	// transfer that to the new keyboard(s) that get created for reverse.
	// When replay is stopped we restore this host keyboard state, see
	// stopReplay().

	for (auto row : xrange(KeyMatrixPosition::NUM_ROWS)) {
		hostKeyMatrix[row] = source.hostKeyMatrix[row];
	}
}

void Keyboard::setFocus(bool newFocus, EmuTime time)
{
	if (newFocus == focus) return;
	focus = newFocus;

	if (!stateChangeDistributor.isReplaying()) {
		syncHostKeyMatrix(time); // release all keys on lost focus
	}
}

/* Received an MSX event
 * Following events get processed:
 *  EventType::KEY_DOWN
 *  EventType::KEY_UP
 */
void Keyboard::signalMSXEvent(const Event& event,
                              EmuTime time) noexcept
{
	bool isKeyEvent = getType(event) == one_of(EventType::KEY_DOWN, EventType::KEY_UP);
	if (isKeyEvent && get_event<KeyEvent>(event).getRepeat()) return;

	if (isKeyEvent) {
		// Ignore possible console on/off events:
		// we do not re-scan the keyboard since this may lead to
		// an unwanted pressing of <return> in MSX after typing
		// "set console off" in the console.
		msxKeyEventQueue.process_asap(time, event);
	} else {
		// joystick and mouse buttons in the key mapping
		processKeyMapping(event, time);
	}
}

std::optional<TclObject> Keyboard::getMappingSetEntry(std::string_view name) const
{
	// (by name, like in parseKeyMapping())
	if (!keyMappingSetSetting) return {};
	return keyMappingSetSetting->getValue().getOptionalDictValue(TclObject(name));
}

// Check the value of a key mapping setting (kbd_key_mapping_<family> or a
// mapping set): a dict with as keys an MSX key name or MATRIX_<row>_<bit>, and
// as values a list of host inputs (BooleanInput). An unknown name is an error; a
// name that this MSX doesn't have makes the entry ignored (the setting is for all
// machines of the family). The names in 'value' are written in their canonical
// spelling (see toString(MsxKeyName)).
void Keyboard::checkKeyMapping(TclObject& value) const
{
	TclObject canonicalValue;
	auto& interp = commandController.getInterpreter();
	auto n = value.getListLength(interp);
	if (n & 1) {
		throw CommandException("Need an even number of elements");
	}
	for (decltype(n) i = 0; i < n; i += 2) {
		std::string_view name = value.getListIndex(interp, i + 0).getString();
		std::string canonicalName;
		if (auto pos = parseMatrixKeyName(name)) {
			canonicalName = matrixKeyName(*pos);
		} else if (auto keyName = parseMsxKeyName(name)) {
			canonicalName = toString(*keyName);
		} else {
			throw CommandException("Unknown MSX key name: \"", name, '"');
		}
		auto inputs = value.getListIndex(interp, i + 1);
		(void)parseBooleanInputList(interp, inputs); // (only check them)
		canonicalValue.addListElement(canonicalName, inputs);
	}
	value = std::move(canonicalValue);
}

// The active key mapping: the family mapping (kbd_key_mapping_<family>) and the
// loaded mapping set (kbd_key_mapping_set_<family>), of which the entries
// replace the ones for the same keys. Both are already checked by
// checkKeyMapping().
void Keyboard::parseKeyMapping(const TclObject& familyMapping, const TclObject& set)
{
	std::vector<KeyMapping> newMappings;

	auto& interp = commandController.getInterpreter();
	for (const auto* value : {&familyMapping, &set}) {
		auto n = value->getListLength(interp);
		for (decltype(n) i = 0; i < n; i += 2) {
			std::string_view name = value->getListIndex(interp, i + 0).getString();
			KeyMapping mapping;
			mapping.machineKeyName = name;
			for (const auto& input : parseBooleanInputList(interp, value->getListIndex(interp, i + 1))) {
				mapping.inputs.push_back({input});
			}
			mapping.key = getMappedKeyPosition(name);
			newMappings.push_back(std::move(mapping));
		}
	}
	// Like in a Tcl dict, a later entry for a key replaces an earlier one:
	// keep the last entry of each name.
	std::ranges::reverse(newMappings);
	std::ranges::stable_sort(newMappings, {}, &KeyMapping::machineKeyName);
	auto duplicates = std::ranges::unique(newMappings, {}, &KeyMapping::machineKeyName);
	newMappings.erase(duplicates.begin(), duplicates.end());
	// Leave out the keys that this MSX doesn't have.
	std::erase_if(newMappings, [](const KeyMapping& m) { return !m.key.isValid(); });

	// only change the mapping when parsing was fully successful
	releaseMappedKeys(getCurrentTime());
	keyMappings = std::move(newMappings);
}

std::string Keyboard::matrixKeyName(KeyMatrixPosition pos)
{
	return strCat("MATRIX_", pos.getRow(), '_', pos.getColumn());
}

// The position of MATRIX_<row>_<bit> (case-insensitive, like the key names), or
// nothing if 'name' isn't that.
std::optional<KeyMatrixPosition> Keyboard::parseMatrixKeyName(std::string_view name)
{
	static constexpr std::string_view prefix = "MATRIX_";
	if (name.size() < prefix.size() ||
	    !StringOp::casecmp{}(name.substr(0, prefix.size()), prefix)) {
		return {};
	}
	auto rowBit = name.substr(prefix.size());
	auto sep = rowBit.find('_');
	if (sep == std::string_view::npos) return {};
	auto row = StringOp::stringToBase<10, unsigned>(rowBit.substr(0, sep));
	auto bit = StringOp::stringToBase<10, unsigned>(rowBit.substr(sep + 1));
	if (!row || !bit ||
	    (*row >= KeyMatrixPosition::NUM_ROWS) ||
	    (*bit >= KeyMatrixPosition::NUM_COLS)) {
		return {};
	}
	return KeyMatrixPosition(*row, *bit);
}

KeyMatrixPosition Keyboard::getMappedKeyPosition(std::string_view name) const
{
	if (auto pos = parseMatrixKeyName(name)) return *pos;
	auto keyName = parseMsxKeyName(name);
	return keyName ? keyboardInfo.getMsxKeyPosition(*keyName) : KeyMatrixPosition{};
}

Keyboard::AutomaticInput Keyboard::getAutomaticInput(KeyMatrixPosition pos) const
{
	AutomaticInput result;
	if (!pos.isValid()) return result;
	auto inMapping = [&](SDL_Keycode keyCode) {
		return std::ranges::any_of(keyMappings, [&](const KeyMapping& mapping) {
			return std::ranges::any_of(mapping.inputs, [&](const KeyMapping::Input& in) {
				const auto* k = std::get_if<BooleanKeyboard>(&in.input);
				return k && (k->getKeyCode() == keyCode);
			});
		});
	};
	auto keyName = [](SDL_Keycode keyCode) {
		return toString(BooleanKeyboard(keyCode));
	};
	switch (keyboardSettings.getMappingMode()) {
	case KeyboardSettings::MappingMode::CHARACTER: {
		// (like in getCharacter(): control characters, e.g. of the DELETE
		// key, don't count)
		auto printable = [&](uint8_t modMask) {
			auto u = keyboardInfo.getUnicode(pos, modMask);
			return u && (*u >= 0x20) && !((0x7F <= *u) && (*u < 0xA0));
		};
		result.viaTyping = printable(0) || printable(KeyInfo::SHIFT_MASK);
		break;
	}
	case KeyboardSettings::MappingMode::KEY:
		for (const auto& m : keyCodeTab) {
			if ((m.msx == pos) && !inMapping(m.hostKeyCode)) {
				result.hostKeys.push_back(keyName(m.hostKeyCode));
			}
		}
		break;
	case KeyboardSettings::MappingMode::POSITIONAL:
		for (const auto& m : scanCodeTab) {
			// (the key mapping matches host keys by keycode)
			auto keyCode = SDL_GetKeyFromScancode(m.hostScanCode, SDL_KMOD_NONE, false);
			// (no keycode: the host keyboard layout has no key with this
			// scancode, e.g. the Japanese keys on a US layout)
			if ((keyCode == SDLK_UNKNOWN) || (getPositionalKey(keyCode, m.hostScanCode) != pos)) continue;
			if (!inMapping(keyCode)) {
				result.hostKeys.push_back(keyName(keyCode));
			}
		}
		break;
	}
	return result;
}

/*
 * Process a host input for the key mapping.
 * @return True iff the event is used by the key mapping (then it must not be
 *         processed further).
 */
bool Keyboard::processKeyMapping(const Event& event, EmuTime time)
{
	if (keyMappings.empty()) return false;

	// In CHARACTER mode a host key that types a character keeps typing it.
	bool ignorePress = (getType(event) == EventType::KEY_DOWN) &&
	                   (getCharacter(get_event<KeyEvent>(event)).first != 0);

	auto getJoyDeadThreshold = [&](JoystickId joyId) {
		return joystickManager.getJoyDeadThreshold(joyId);
	};
	bool used = false;
	for (auto& mapping : keyMappings) {
		for (auto& in : mapping.inputs) {
			auto onOff = match(in.input, event, getJoyDeadThreshold);
			if (!onOff) continue;
			if (*onOff) {
				if (ignorePress) continue;
			} else {
				// (a release is only used after a press that was)
				if (!in.active) continue;
			}
			used = true;
			if (in.active == *onOff) continue; // (e.g. a joystick axis that moves further)
			in.active = *onOff;
			setMappedInput(time, mapping.key, *onOff);
		}
	}
	return used;
}

// An input of the key mapping for the MSX key at 'pos' becomes active or
// inactive: the key is pressed while any of its inputs is active.
void Keyboard::setMappedInput(EmuTime time, KeyMatrixPosition pos, bool active)
{
	auto& count = mappedInputCount[pos.getRow()][pos.getColumn()];
	if (active ? (count++ == 0) : (--count == 0)) {
		pressMappedKey(time, pos, active);
	}
}

void Keyboard::pressMappedKey(EmuTime time, KeyMatrixPosition pos, bool down)
{
	// The CAPS lock is counted in locksOn (also used when the BIOS doesn't
	// keep it, see BiosLockCheck), like with the host Caps Lock key.
	if (down && (pos == modifierPos[KeyInfo::Modifier::CAPS])) {
		locksOn ^= KeyInfo::CAPS_MASK;
	}
	updateKeyMatrix(time, down, pos);
}

// Release the MSX keys pressed via the key mapping, and forget which of its
// inputs are active (when the mapping changes, or on focus loss).
void Keyboard::releaseMappedKeys(EmuTime time)
{
	for (auto& mapping : keyMappings) {
		for (auto& in : mapping.inputs) {
			if (!in.active) continue;
			in.active = false;
			setMappedInput(time, mapping.key, false);
		}
	}
}

void Keyboard::signalStateChange(const StateChange& event)
{
	const auto* kms = std::get_if<KeyMatrixState>(&event);
	if (!kms) return;

	userKeyMatrix[kms->getRow()] &= uint8_t(~kms->getPress());
	userKeyMatrix[kms->getRow()] |=          kms->getRelease();
	keysChanged = true; // do ghosting at next getKeys()

	for (auto& check : biosLockChecks) {
		if (!check.isActive() || !(modifierIsLock & check.getMask())) continue;
		auto pos = modifierPos[check.getModifier()];
		if (kms->getRow() != pos.getRow()) continue;
		if (kms->getPress() & pos.getMask()) {
			check.keyPress(kms->getTime());
		} else if (kms->getRelease() & pos.getMask()) {
			check.keyRelease(kms->getTime());
		}
	}
}

void Keyboard::stopReplay(EmuTime time) noexcept
{
	syncHostKeyMatrix(time);
}

void Keyboard::syncHostKeyMatrix(EmuTime time)
{
	if (!focus) {
		// On focus loss, all keys are released in the matrix. Also forget
		// the host inputs of the key mapping that are held, to match this
		// state and prevent subsequent events from being dropped.
		// Only clear when !focus so that stopReplay() can preserve held keys.
		releaseMappedKeys(time);
	}
	for (auto [row, hkm] : enumerate(hostKeyMatrix)) {
		changeKeyMatrixEvent(time, uint8_t(row), hkm);
	}
	msxModifiers = 0xff;
	msxKeyEventQueue.clear();
	lastUnicodeForScancode.clear();
	charInfoOfHeldHostKeys.clear();
}

uint8_t Keyboard::getLockMods() const
{
	uint8_t mods = modifierIsLock;
	for (const auto& check : biosLockChecks) {
		if (check.isActive() && !check.biosKeepsLock() && !check.countsAsFallback()) {
			mods &= uint8_t(~check.getMask());
		}
	}
	return mods;
}

uint8_t Keyboard::getLocksOn() const
{
	uint8_t locks = locksOn;
	auto mods = getLockMods();
	auto time = keybDebuggable.getMotherBoard().getCurrentTime();
	for (const auto& check : biosLockChecks) {
		if (check.isActive() && check.biosKeepsLock() && (mods & check.getMask())) {
			locks &= uint8_t(~check.getMask());
			if (check.isLockOn(time)) locks |= check.getMask();
		}
	}
	return locks;
}

uint8_t Keyboard::getActiveModifiers() const
{
	auto matrix = getKeys();
	uint8_t pressed = 0;
	for (auto [i, mp] : enumerate(modifierPos)) {
		if (mp.isValid() && !(matrix[mp.getRow()] & mp.getMask())) {
			pressed |= uint8_t(1 << i);
		}
	}
	auto lockMods = getLockMods();
	return uint8_t((pressed & ~lockMods) | (getLocksOn() & lockMods));
}

uint8_t Keyboard::getBiosLockMask() const
{
	uint8_t mask = 0;
	for (const auto& check : biosLockChecks) {
		if (check.isActive() && !check.countsAsFallback()) mask |= check.getMask();
	}
	return mask;
}

uint8_t Keyboard::needsLockToggle(const UnicodeKeymap::KeyInfo& keyInfo) const
{
	const auto& unicodeKeymap = keyboardInfo.getUnicodeKeymap();
	return getLockMods()
	     & (getLocksOn() ^ keyInfo.modMask)
	     & unicodeKeymap.getRelevantMods(keyInfo);
}

Keyboard::BiosLockCheck::BiosLockCheck(
		Scheduler& scheduler_, Keyboard& keyboard_, Matrix matrix,
		KeyInfo::Modifier modifier_, const char* name_, bool countAsFallback_)
	: Schedulable(scheduler_), keyboard(keyboard_), modifier(modifier_)
	, address   (getLockVariable(matrix, modifier_).address)
	, lockBit   (getLockVariable(matrix, modifier_).bit)
	, changeMask(getLockVariable(matrix, modifier_).changeMask)
	, name(name_), countAsFallback(countAsFallback_)
{
}

uint8_t Keyboard::BiosLockCheck::readVariable(EmuTime time) const
{
	// The variable is read through the current slot selection, and the BIOS
	// switches page 3 to another slot (for an interslot call) only with
	// interrupts disabled. So while they are disabled, use the value read
	// while they were last enabled. (A lock change made with interrupts
	// disabled, e.g. in the interrupt handler, is seen once they're enabled.)
	auto& motherBoard = keyboard.keybDebuggable.getMotherBoard();
	if (motherBoard.getCPU().getRegisters().getIFF1() || !lastValue) {
		lastValue = motherBoard.getCPUInterface().peekMem(address, time);
	}
	return *lastValue;
}

bool Keyboard::BiosLockCheck::isLockOn(EmuTime time) const
{
	return readVariable(time) & lockBit;
}

// Measured on all BIOSes with a CODE/KANA or GRAPH lock, and for CAPS on all
// MSX main ROMs and the SVI-318/328: the BIOS toggles the lock at most 61 ms
// after a press of 65 ms (it scans the keyboard at least every 60 ms), and
// starts repeating a held key after 621 ms or more. Sega BASIC Level IIIA:
// at most 74 ms, repeats after about 575 ms. So after CHECK_DELAY it has
// handled a press, but not repeated it yet. A press shorter than MIN_PRESS
// may not have been seen by the BIOS at all, so it can't show that there's no
// lock (the auto-toggle presses for 1/15 s, just above it).
static constexpr auto CHECK_DELAY = EmuDuration::msec(100);
static constexpr auto MIN_PRESS   = EmuDuration::msec(65);

void Keyboard::BiosLockCheck::keyPress(EmuTime time)
{
	// Each new press starts a new check (also when two quick presses would
	// otherwise cancel each other out).
	pressTime = time;
	variableBefore = readVariable(time) & changeMask;
	shortPress = false;
	removeSyncPoint();
	setSyncPoint(time + CHECK_DELAY);
}

void Keyboard::BiosLockCheck::keyRelease(EmuTime time)
{
	if ((time - pressTime) < MIN_PRESS) {
		shortPress = true;
	}
}

void Keyboard::BiosLockCheck::executeUntil(EmuTime time)
{
	bool changed = (readVariable(time) & changeMask) != variableBefore;
	if (!changed && shortPress) return; // can't tell
	if (changed != keepsLock) {
		keyboard.debug("BIOS keeps the %s lock: %s\n", name, changed ? "yes" : "no");
	}
	keepsLock = changed;
}

bool Keyboard::isKeyMatrixPressed(KeyMatrixPosition pos) const
{
	if (!pos.isValid()) return false;
	auto row = pos.getRow();
	auto mask = pos.getMask();
	return ((hostKeyMatrix[row] & mask) == 0) &&
	       ((userKeyMatrix[row] & mask) == 0);
}

void Keyboard::pressKeyMatrixEvent(EmuTime time, KeyMatrixPosition pos)
{
	if (!pos.isValid()) {
		// No such key.
		return;
	}
	if (isKeyMatrixPressed(pos)) {
		// Won't have any effect, ignore.
		return;
	}
	auto row = pos.getRow();
	changeKeyMatrixEvent(time, row, hostKeyMatrix[row] & ~pos.getMask());
}

void Keyboard::releaseKeyMatrixEvent(EmuTime time, KeyMatrixPosition pos)
{
	if (!pos.isValid()) {
		// No such key.
		return;
	}
	auto row = pos.getRow();
	auto release = pos.getMask();
	if (((hostKeyMatrix[row] & release) == release) &&
	    ((userKeyMatrix[row] & release) == release)) {
		// Won't have any effect, ignore.
		// Test scenario: during replay, exit the openmsx console with
		// the 'toggle console' command. The 'enter,release' event will
		// end up here. But it shouldn't stop replay.
		return;
	}
	changeKeyMatrixEvent(time, row, hostKeyMatrix[row] | release);
}

void Keyboard::changeKeyMatrixEvent(EmuTime time, uint8_t row, uint8_t newValue)
{
	if (!focus) newValue = 0xff;

	// This method already updates hostKeyMatrix[],
	// userKeyMatrix[] will soon be updated via KeyMatrixState events.
	hostKeyMatrix[row] = newValue;

	uint8_t diff = userKeyMatrix[row] ^ newValue;
	if (diff == 0) return;
	uint8_t press   = userKeyMatrix[row] & diff;
	uint8_t release = newValue           & diff;
	stateChangeDistributor.distributeNew<KeyMatrixState>(
		time, row, press, release);
}

/*
 * Text without a key: a key event without scancode, which InputEventGenerator
 * makes from text input (see splitText() there). For example the text that an
 * input method composes from a dead key and the next key, or the second and
 * further characters of a text input event. The host never sends a release
 * event for it.
 */
// Stored in 'lastUnicodeForScancode' for a key that doesn't press anything in
// the MSX, so that its release doesn't release anything either.
static constexpr unsigned IGNORED_KEY = unsigned(-1);

static bool isTextWithoutKey(const KeyEvent& keyEvent)
{
	return keyEvent.getScanCode() == SDL_SCANCODE_UNKNOWN;
}

/*
 * Is this the release of the CODE/KANA key that MsxKeyEventQueue::processFront()
 * puts in the queue after a character was typed with CODE/KANA? That event has
 * the keycode of the right ALT key and no scancode; real host key events always
 * have a scancode.
 */
static bool isCodeKanaRelease(bool down, const KeyEvent& keyEvent)
{
	if (down || !isTextWithoutKey(keyEvent)) return false;
	if (keyEvent.getKeyCode() == SDLK_RALT) return true;

	// BACKWARDS COMPATIBILITY: in savestates and replays made with the former
	// kbd_code_kana_host_key setting, this event has the keycode of the host
	// key in that setting instead: one of the keys below (all the values it
	// allowed). New savestates and replays always have the right ALT key
	// here, so this can be removed when those old ones no longer matter.
	return keyEvent.getKeyCode() == one_of(
		SDLK_APPLICATION, SDLK_RCTRL, SDLK_HENKAN, SDLK_MUHENKAN,
		SDLK_RSHIFT, SDLK_RGUI, SDLK_LGUI, SDLK_HELP, SDLK_UNDO,
		SDLK_END, SDLK_PAGEUP, SDLK_PAGEDOWN);
}

/*
 * @return True iff a release event for the CODE/KANA key must be scheduled.
 */
bool Keyboard::processQueuedEvent(const Event& event, EmuTime time)
{
	auto mode = keyboardSettings.getMappingMode();

	const auto& keyEvent = get_event<KeyEvent>(event);
	bool down = getType(event) == EventType::KEY_DOWN;
	auto key = keyEvent.getKey();

	// Check if the host keyboard is a Japanese keyboard. If so, ignore the GRAVE key.
	// Reason:
	// On Windows with a Japanese keyboard layout, the "Half-width/Full-width" key
	// does not send a release event. This causes the key to get stuck in a pressed state.
	// This key is for switching input modes, but its physical location is the GRAVE key.
	// Japanese MSX does not have a GRAVE key and does not use it, so we simply ignore it.
	// Previously, we could easily ignore it because the scancode was UNKNOWN.
	// Recently, it started reporting as a GRAVE key scancode, so we changed the condition here.
	if (hostKeyMap == HostKeyMap::UNKNOWN) {
		// (key_event=false: the actual layout, not changed by SDL_HINT_KEYCODE_OPTIONS)
		if (SDL_GetKeyFromScancode(SDL_SCANCODE_LEFTBRACKET, SDL_KMOD_NONE, false) == SDLK_AT) {
			hostKeyMap = HostKeyMap::JP;
		} else {
			hostKeyMap = HostKeyMap::EN;
		}
	}

	if (down) {
		auto codepointToUtf8 = [](uint32_t cp) {
			std::array<char, 4> buffer;
			auto* start = buffer.data();
			auto* end = utf8::unchecked::append(cp, start);
			return std::string(start, end);
		};

		// TODO: refactor debug(...) method to expect a std::string and then adapt
		// all invocations of it to provide a properly formatted string, using the C++
		// features for it.
		// Once that is done, debug(...) can pass the c_str() version of that string
		// to ad_printf(...) so that I don't have to make an explicit ad_printf(...)
		// invocation for each debug(...) invocation
		debug("Key pressed, unicode: 0x%04x (%s), keyCode: 0x%05x (%s), scanCode: 0x%03x (%s), keyName: %s\n",
		      keyEvent.getUnicode(),
		      codepointToUtf8(keyEvent.getUnicode()).c_str(),
		      keyEvent.getKeyCode(),
		      SDL_GetKeyName(keyEvent.getKeyCode()),
		      keyEvent.getScanCode(),
		      SDL_GetScancodeName(keyEvent.getScanCode()),
		      key.toString().c_str());
	} else {
		debug("Key released, keyCode: 0x%05x (%s), scanCode: 0x%03x (%s), keyName: %s\n",
		      keyEvent.getKeyCode(),
		      SDL_GetKeyName(keyEvent.getKeyCode()),
		      keyEvent.getScanCode(),
		      SDL_GetScancodeName(keyEvent.getScanCode()),
		      key.toString().c_str());
	}

	if ((keyEvent.getScanCode() == SDL_SCANCODE_GRAVE) && (hostKeyMap == HostKeyMap::JP)) {
		// To work around a Japanese keyboard Kanji mode bug. (Multi-character
		// input makes a keydown event without keyrelease message.)
		return false;
	}

	if (isCodeKanaRelease(down, keyEvent)) {
		updateKeyMatrix(time, false, modifierPos[KeyInfo::Modifier::CODE]);
		return false;
	}

#ifdef __APPLE__
	if ((key.mod & SDL_KMOD_GUI) &&
	    (((mode == KeyboardSettings::MappingMode::POSITIONAL) && (key.scancode == SDL_SCANCODE_I)) ||
	     ((mode != KeyboardSettings::MappingMode::POSITIONAL) && (key.keycode == SDLK_I)))) {
		// Apple keyboards don't have an Insert key, use Cmd+I as an alternative.
		processKeyMapping(down ? Event(KeyDownEvent::create(SDLK_INSERT))
		                       : Event(KeyUpEvent::create(SDLK_INSERT)), time);
		return false;
	}
#endif

	if constexpr (!SANE_CAPSLOCK_BEHAVIOR) {
		if (key.keycode == SDLK_CAPSLOCK) {
			// Every CAPS lock event is a key press (see
			// SANE_CAPSLOCK_BEHAVIOR): press it now, and release it
			// a bit later (see executeUntil()).
			processKeyMapping(KeyDownEvent::create(SDLK_CAPSLOCK), time);
			setSyncPoint(time + EmuDuration::hz(10)); // 0.1s (in MSX time)
			return false;
		}
	}

	if (processKeyMapping(event, time)) {
		if (!down && (key.keycode == SDLK_CAPSLOCK)) {
			// When the key was held long enough, the BIOS repeated it
			// and toggled its lock several times: align it with the
			// host again once the BIOS has handled the release.
			capsLockAligner.alignAt(time + CHECK_DELAY);
		}
		return false;
	}

	if (isTextWithoutKey(keyEvent) &&
	    (mode != KeyboardSettings::MappingMode::CHARACTER)) {
		// Text without a key (see isTextWithoutKey()) is only used
		// in CHARACTER mode.
		return false;
	}
	return processKeyEvent(time, down, keyEvent);
}

void Keyboard::executeUntil(EmuTime time)
{
	// (only used without SANE_CAPSLOCK_BEHAVIOR, see processQueuedEvent())
	processKeyMapping(KeyUpEvent::create(SDLK_CAPSLOCK), time);
}

bool Keyboard::signalEvent(const Event& event)
{
	if (getType(event) == EventType::KEYMAP_CHANGED) {
		// check hostKeyMap at Next keyEvent
		hostKeyMap = HostKeyMap::UNKNOWN;
	}
	return false;
}

KeyMatrixPosition Keyboard::getPositionalKey(SDL_Keycode keyCode, SDL_Scancode scanCode) const
{
	if ((keyCode == SDLK_RIGHTBRACKET) && (scanCode == SDL_SCANCODE_BACKSLASH)) {
		// host: Japanese keyboard "]" -> position as -> US keyboard "GRAVE"
		scanCode = SDL_SCANCODE_GRAVE;
	}
	const auto* mapping = binary_find(scanCodeTab, scanCode, {}, &ScanCodeMsxMapping::hostScanCode);
	return mapping ? mapping->msx : KeyMatrixPosition{};
}

/*
 * Process an SDL key press/release event of a host key that is not in the key
 * mapping and that isn't processed as a unicode character (e.g. in KEY mode,
 * or CTRL+character): map it by the built-in tables of the character keys.
 */
void Keyboard::processSdlKey(EmuTime time, SDLKey key)
{
	auto process = [&](KeyMatrixPosition pos) {
		assert(pos.isValid());
		updateKeyMatrix(time, key.down, pos);
	};

	bool positional = keyboardSettings.getMappingMode() == KeyboardSettings::MappingMode::POSITIONAL;
	if (positional) {
		if (auto pos = getPositionalKey(key.keycode, key.scancode); pos.isValid()) {
			process(pos);
		}
	} else {
		if (const auto* mapping = binary_find(keyCodeTab, key.keycode, {}, &KeyCodeMsxMapping::hostKeyCode)) {
			process(mapping->msx);
		} else if (auto pos = getKeyForCharacter(key.keycode, keyboardInfo.getUnicodeKeymap()); pos.isValid()) {
			// a host key that isn't in the table (e.g. 'é' on a French
			// host keyboard): the key of this MSX with that character
			process(pos);
		}
	}
}

/*
 * Update the MSX keyboard matrix
 */
void Keyboard::updateKeyMatrix(EmuTime time, bool down, KeyMatrixPosition pos)
{
	if (!pos.isValid()) {
		// No such key.
		return;
	}
	if (down) {
		pressKeyMatrixEvent(time, pos);
		// Keep track of the MSX modifiers.
		// The MSX modifiers sometimes get overruled by the unicode character
		// processing, in which case the unicode processing must be able to
		// restore them to the real key-combinations pressed by the user.
		for (auto [i, mp] : enumerate(modifierPos)) {
			if (pos == mp) {
				msxModifiers &= uint8_t(~(1 << i));
			}
		}
	} else {
		releaseKeyMatrixEvent(time, pos);
		for (auto [i, mp] : enumerate(modifierPos)) {
			if (pos == mp) {
				msxModifiers |= 1 << i;
			}
		}
	}
}

/*
 * Process an SDL key event;
 *  Check if it is a special key, in which case it can be directly
 *  mapped to the MSX matrix.
 *  Otherwise, retrieve the unicode character value for the event
 *  and map the unicode character to the key-combination that must
 *  be pressed to generate the equivalent character on the MSX
 * @return True iff a release event for the CODE/KANA key must be scheduled.
 */
bool Keyboard::processKeyEvent(EmuTime time, bool down, const KeyEvent& keyEvent)
{
	auto scanCode = keyEvent.getScanCode();
	auto key = keyEvent.getKey();

	if (down) {
		auto [unicode, keyInfo] = getCharacter(keyEvent);

		// Remember which unicode character is currently derived
		// from this SDL key. It must be stored here (during key-press)
		// because during key-release SDL never returns the unicode
		// value (it always returns the value 0). But we must know
		// the unicode value in order to be able to perform the correct
		// key-combination-release in the MSX
		if (auto it = std::ranges::lower_bound(lastUnicodeForScancode, scanCode, {}, &std::pair<int32_t, uint32_t>::first);
		    (it != lastUnicodeForScancode.end()) && (it->first == scanCode)) {
			// after a while we can overwrite existing elements, and
			// then we stop growing/reallocating this vector
			it->second = unicode;
		} else {
			// insert new element (in the right location)
			lastUnicodeForScancode.emplace(it, scanCode, unicode);
		}

		if (unicode == IGNORED_KEY) {
			return false;
		} else if (unicode == 0) {
			// It was an ambiguous key (numeric key-pad, CTRL+character)
			// or a special key according to SDL (like HOME, INSERT, etc)
			// or a first keystroke of a composed key
			// (e.g. altr-gr + = on azerty keyboard) or driver is in
			// direct SDL mapping mode:
			// Perform direct SDL matrix to MSX matrix mapping
			// But only when it is not a first keystroke of a
			// composed key
			if (!(key.mod & SDL_KMOD_MODE)) {
				processSdlKey(time, key);
			}
			return false;
		} else {
			// It is a unicode character; map it to the right key-combination
			return pressUnicodeByUser(time, keyInfo, unicode, true);
		}
	} else {
		// key was released
		auto it = std::ranges::lower_bound(lastUnicodeForScancode, scanCode, {}, &std::pair<int32_t, uint32_t>::first);
		unsigned unicode = ((it != lastUnicodeForScancode.end()) && (it->first == scanCode))
		                 ? it->second // get the unicode that was derived from this key
		                 : 0;
		if (unicode == IGNORED_KEY) {
			// nothing was pressed for this key
		} else if (unicode == 0) {
			// It was a special key, perform matrix to matrix mapping
			// But only when it is not a first keystroke of a
			// composed key
			if (!(key.mod & SDL_KMOD_MODE)) {
				processSdlKey(time, key);
			}
		} else {
			// It was a unicode character; map it to the right key-combination
			const auto& unicodeKeymap = keyboardInfo.getUnicodeKeymap();
			pressUnicodeByUser(time, unicodeKeymap.get(unicode), unicode, false);
		}
		return false;
	}
}

// The keys of the host keypad that type a character, with the name of the
// MSX keypad key with that character.
static constexpr auto keypadKeyNames = std::to_array<std::pair<SDL_Keycode, MsxKeyName>>({
	{SDLK_KP_0, MsxKeyName::NUMPAD_0}, {SDLK_KP_1, MsxKeyName::NUMPAD_1}, {SDLK_KP_2, MsxKeyName::NUMPAD_2},
	{SDLK_KP_3, MsxKeyName::NUMPAD_3}, {SDLK_KP_4, MsxKeyName::NUMPAD_4}, {SDLK_KP_5, MsxKeyName::NUMPAD_5},
	{SDLK_KP_6, MsxKeyName::NUMPAD_6}, {SDLK_KP_7, MsxKeyName::NUMPAD_7}, {SDLK_KP_8, MsxKeyName::NUMPAD_8},
	{SDLK_KP_9, MsxKeyName::NUMPAD_9}, {SDLK_KP_PERIOD, MsxKeyName::NUMPAD_PERIOD},
	{SDLK_KP_DIVIDE, MsxKeyName::NUMPAD_SLASH}, {SDLK_KP_MULTIPLY, MsxKeyName::NUMPAD_ASTERISK},
	{SDLK_KP_MINUS, MsxKeyName::NUMPAD_MINUS}, {SDLK_KP_PLUS, MsxKeyName::NUMPAD_PLUS},
	{SDLK_KP_EQUALS, MsxKeyName::NUMPAD_EQUALS},
});

/*
 * The character that a host key press types on the MSX, with the MSX key
 * combination for it. Or 0 when the key is mapped by its keycode instead: in
 * KEY and POSITIONAL mode, for a key without a character (or one this MSX
 * can't type), and for a key of the numeric keypad that this MSX has. Or
 * IGNORED_KEY for a dead key: it types its character together with the next
 * key.
 */
std::pair<unsigned, KeyInfo> Keyboard::getCharacter(const KeyEvent& keyEvent) const
{
	if (keyboardSettings.getMappingMode() == one_of(KeyboardSettings::MappingMode::KEY,
	                                                KeyboardSettings::MappingMode::POSITIONAL)) {
		return {0, {}};
	}
	// The host keypad presses the key of the MSX keypad with the same name
	// (see the key mapping), also in CHARACTER mode: its characters are also
	// typed by other keys (e.g. the digits of the main keyboard). But a key
	// of the keypad that this MSX doesn't have types its character.
	auto keyCode = keyEvent.getKeyCode();
	if (auto it = std::ranges::find(keypadKeyNames, keyCode, &std::pair<SDL_Keycode, MsxKeyName>::first);
	    (it != keypadKeyNames.end()) && keyboardInfo.getMsxKeyPosition(it->second).isValid()) {
		return {0, {}};
	}
	if (keyEvent.isDeadKey()) {
		// The host combines the dead key with the next key into a
		// character, which arrives with that next key. So the dead
		// key itself doesn't press anything in the MSX.
		return {IGNORED_KEY, {}};
	}
	unsigned unicode = keyEvent.getUnicode();
	if ((unicode < 0x20) || ((0x7F <= unicode) && (unicode < 0xA0))) {
		// Control character in C0 or C1 range.
		// Use SDL's interpretation instead.
		return {0, {}};
	}
	if (utf8::is_pua(unicode)) {
		// Code point in Private Use Area: undefined by Unicode,
		// so we rely on SDL's interpretation instead.
		// For example the Mac's cursor keys are in this range.
		return {0, {}};
	}
	const auto& unicodeKeymap = keyboardInfo.getUnicodeKeymap();
	auto keyInfo = unicodeKeymap.get(unicode);
	if (!keyInfo.isValid()) {
		// Unicode does not exist in our mapping; try to process
		// the key using its keycode instead.
		return {0, {}};
	}
	return {unicode, keyInfo};
}

void Keyboard::processCmd(Interpreter& interp, std::span<const TclObject> tokens, bool up)
{
	unsigned row  = tokens[1].getInt(interp);
	unsigned mask = tokens[2].getInt(interp);
	if (row >= KeyMatrixPosition::NUM_ROWS) {
		throw CommandException("Invalid row");
	}
	if (mask >= 256) {
		throw CommandException("Invalid mask");
	}
	if (up) {
		cmdKeyMatrix[row] |= narrow_cast<uint8_t>(mask);
	} else {
		cmdKeyMatrix[row] &= narrow_cast<uint8_t>(~mask);
	}
	keysChanged = true;
}

/* Returns the non-lock modifiers that must be pressed in the MSX for this
 * character. pressUnicodeByUser() releases the other non-lock modifiers,
 * unless the user holds them (CTRL, GRAPH, CODE).
 */
uint8_t Keyboard::getNeededModifiers(
	UnicodeKeymap::KeyInfo keyInfo, unsigned unicode) const
{
	auto needed = uint8_t(keyInfo.modMask & ~modifierIsLock);
	if (('A' <= unicode && unicode <= 'Z') || ('a' <= unicode && unicode <= 'z')) {
		// For a-z and A-Z, SHIFT is as the user holds it, this to cater
		// for difference in behaviour between host and emulated machine
		// with respect to how the combination of CAPSLOCK and SHIFT is
		// interpreted for these characters.
		needed &= ~KeyInfo::SHIFT_MASK;
		if (!(msxModifiers & KeyInfo::SHIFT_MASK)) needed |= KeyInfo::SHIFT_MASK;
	}
	return needed;
}

/*
 * This routine processes unicode characters. It maps a unicode character
 * to the correct key-combination on the MSX.
 *
 * There are a few caveats with respect to the MSX and Host modifier keys
 * that you must be aware about if you want to understand why the routine
 * works as it works.
 *
 * Row 6 of the MSX keyboard matrix contains the MSX modifier keys:
 *   CTRL, CODE, GRAPH and SHIFT
 *
 * The SHIFT key is also a modifier key on the host machine. However, the
 * SHIFT key behaviour can differ between HOST and MSX for all 'special'
 * characters (anything but A-Z).
 * For example, on AZERTY host keyboard, user presses SHIFT+& to make the '1'
 * On MSX QWERTY keyboard, the same key-combination leads to '!'.
 * So this routine must not only PRESS the SHIFT key when required according
 * to the unicode mapping table but it must also RELEASE the SHIFT key for all
 * these special keys when the user PRESSES the key/character.
 *
 * On the other hand, for A-Z, this routine must not touch the SHIFT key at all.
 * Otherwise it might give strange behaviour when CAPS lock is on (which also
 * acts as a key-modifier for A-Z). The routine can rely on the fact that
 * SHIFT+A-Z behaviour is the same on all host and MSX keyboards. It is
 * approximately the only part of keyboards that is de-facto standardized :-)
 *
 * For the other modifiers (CTRL, CODE and GRAPH), the routine PRESSES them
 * when the character needs them, and RELEASES them when it doesn't, except
 * when the user holds them. The host keys that map to CODE and GRAPH do not
 * work as modifiers on the host itself: 'ALT-A' on the host leads to unicode
 * character 'a', just like only pressing the 'A' key. The MSX however must
 * know about the difference, so these stay pressed while the user holds them.
 *
 * When typing fast, the next character key is often pressed before the
 * previous one is released. The MSX has only one set of modifier keys for all
 * held keys, so when the characters of two held keys need different
 * modifiers, they can't both be right: the MSX would see characters that were
 * never typed. Therefore charInfoOfHeldHostKeys remembers which character
 * keys are held, and which modifiers their characters need. With that:
 * - When a key is pressed, the held keys whose character needs other
 *   modifiers are first released in the MSX. The MSX has already seen those
 *   characters, so nothing is lost, and the modifiers can then be set exactly
 *   for the new character. Their host keys are still held, see
 *   CharInfoOfHeldHostKey::releasedInMsx.
 * - When a key is released, the modifiers are restored to what the user
 *   holds, plus the ones that the characters of the other held keys still
 *   need.
 *
 * As a reminder: here is the build-up of row 6 of the MSX key matrix
 *              7    6     5     4    3      2     1    0
 * row  6   |  F3 |  F2 |  F1 | code| caps|graph| ctrl|shift|
 */
bool Keyboard::pressUnicodeByUser(
		EmuTime time, UnicodeKeymap::KeyInfo keyInfo, unsigned unicode,
		bool down)
{
	bool insertCodeKanaRelease = false;
	if (down) {
		if ((needsLockToggle(keyInfo) & KeyInfo::CODE_MASK) &&
				keyboardSettings.getAutoToggleCodeKanaLock() &&
				!isKeyMatrixPressed(modifierPos[KeyInfo::Modifier::CODE])) {
			// Code Kana locks, is in wrong state and must be auto-toggled:
			// Toggle it by pressing the lock key and scheduling a
			// release event.
			// Only do this when the CODE/KANA key is currently released,
			// because only then does the MSX see a new key-press edge and
			// actually toggle its lock. While the user is holding the host
			// CODE/KANA key (typically AltGr, which on many host layouts is
			// needed to type '@', '#', ...) the key is already down, so the
			// MSX would toggle nothing. In that case simply type the
			// character with CODE/KANA held, like a real MSX.
			pressKeyMatrixEvent(time, modifierPos[KeyInfo::Modifier::CODE]);
			insertCodeKanaRelease = true;
		} else {
			// Press the character key and related modifiers
			// Ignore the CODE key in case that Code Kana locks
			// (e.g. do not press it).
			// Ignore the GRAPH key in case that Graph locks
			// Always ignore CAPSLOCK mask (assume that user will
			// use real CAPS lock to switch/ between hiragana and
			// katakana on japanese model)
			auto needed = getNeededModifiers(keyInfo, unicode);
			// A character key that is still held on the host, but whose
			// character needs other modifiers (e.g. when typing fast): the
			// MSX has already seen it, so release it now. Otherwise it
			// would get the modifiers of this character, or the other way
			// around.
			for (auto& h : charInfoOfHeldHostKeys) {
				if (!h.releasedInMsx && (h.neededModifiers != needed)) {
					releaseKeyMatrixEvent(time, h.pos);
					h.releasedInMsx = true;
				}
			}
			pressKeyMatrixEvent(time, keyInfo.pos);

			// Press the modifiers this character needs, and release the
			// other ones. For SHIFT that's all: the user's SHIFT is already
			// part of the character (on the host it decides which character
			// is typed, and for a-z and A-Z getNeededModifiers() takes it as
			// the user holds it). CTRL, GRAPH and CODE don't change the host
			// character (ALT+A still gives 'a'), so when the user holds
			// them, they stay pressed.
			auto userHolds = [&](uint8_t bit) { return !(msxModifiers & bit); };
			for (auto [i, mp] : enumerate(modifierPos)) {
				auto bit = uint8_t(1 << i);
				if (modifierIsLock & bit) continue;
				if (needed & bit) {
					pressKeyMatrixEvent(time, mp);
				} else if ((bit == KeyInfo::SHIFT_MASK) || !userHolds(bit)) {
					releaseKeyMatrixEvent(time, mp);
				}
			}
			charInfoOfHeldHostKeys.push_back({unicode, keyInfo.pos, needed, false});
		}
	} else {
		auto it = std::ranges::find(charInfoOfHeldHostKeys, unicode, &CharInfoOfHeldHostKey::unicode);
		bool alreadyReleased = (it != charInfoOfHeldHostKeys.end()) && it->releasedInMsx;
		if (it != charInfoOfHeldHostKeys.end()) charInfoOfHeldHostKeys.erase(it);
		if (alreadyReleased) {
			// The MSX key was released when another key was pressed, and
			// the modifiers now belong to the character of that key, so
			// this host release must not change anything.
			return false;
		}
		releaseKeyMatrixEvent(time, keyInfo.pos);

		// Restore non-lock modifier keys: do not simply unpress graph,
		// ctrl, code and shift, but restore them to the values currently
		// pressed by the user, plus the ones that the characters of the
		// still held keys need.
		uint8_t stillNeeded = 0;
		for (const auto& h : charInfoOfHeldHostKeys) {
			if (!h.releasedInMsx) stillNeeded |= h.neededModifiers;
		}
		for (auto [i, mp] : enumerate(modifierPos)) {
			if (!((modifierIsLock >> i) & 1)) {
				if (((msxModifiers >> i) & 1) && !((stillNeeded >> i) & 1)) {
					releaseKeyMatrixEvent(time, mp);
				} else {
					pressKeyMatrixEvent(time, mp);
				}
			}
		}
	}
	keysChanged = true;
	return insertCodeKanaRelease;
}

/*
 * Press an ASCII character. It is used by the 'Insert characters'
 * function that is exposed to the console.
 * The characters are inserted in a separate keyboard matrix, to prevent
 * interference with the keypresses of the user on the MSX itself.
 *
 * @returns:
 *   zero  : handling this character is done
 * non-zero: typing this character needs additional actions
 *    bits 0-4: release these modifiers and call again
 *    bit   7 : simply call again (used by SHIFT+GRAPH heuristic)
 */
uint8_t Keyboard::pressAscii(unsigned unicode, bool down, bool mayToggleLocks)
{
	uint8_t releaseMask = 0;
	const auto& unicodeKeymap = keyboardInfo.getUnicodeKeymap();
	UnicodeKeymap::KeyInfo keyInfo = unicodeKeymap.get(unicode);
	if (!keyInfo.isValid()) {
		return releaseMask;
	}
	uint8_t modMask = keyInfo.modMask & ~modifierIsLock;
	if (down) {
		// check for modifier toggles
		uint8_t toggleLocks = needsLockToggle(keyInfo);
		if (toggleLocks && !mayToggleLocks) {
			debug("Giving up toggling locks %02X\n", toggleLocks);
			toggleLocks = 0;
		}
		for (auto [i, mp] : enumerate(modifierPos)) {
			if ((toggleLocks >> i) & 1) {
				debug("Toggling lock %d\n", i);
				locksOn ^= uint8_t((1 << i) & ~getBiosLockMask());
				releaseMask |= 1 << i;
				typeKeyMatrix[mp.getRow()] &= uint8_t(~mp.getMask());
			}
		}
		if (releaseMask == 0) {
			debug("Key pasted, unicode: 0x%04x, row: %02d, col: %d, modMask: %02x\n",
			      unicode, keyInfo.pos.getRow(), keyInfo.pos.getColumn(), modMask);
			// Workaround MSX-BIOS(?) bug/limitation:
			//
			// Under these conditions:
			// - Typing a graphical MSX character 00-1F (such a char 'x' gets
			//   printed as chr$(1) followed by chr$(x+64)).
			// - Typing this character requires pressing SHIFT+GRAPH and one
			//   'regular' key.
			// - And all 3 keys are immediately pressed simultaneously.
			// Then, from time to time, instead of the intended character 'x'
			// (00-1F), the wrong character 'x+64' gets printed.
			// When first SHIFT+GRAPH is pressed, and only one frame later the
			// other keys is pressed (additionally), this problem seems to
			// disappear.
			//
			// After implementing the above we found that a similar problem
			// occurs when:
			// - a GRAPH + <x> (without SHIFT) key combo is typed
			// - immediately after a key combo with GRAPH + SHIFT + <x>.
			// For example:
			//   type "\u2666\u266a"
			// from time to time 2nd character got wrongly typed as a
			// 'M' (instead of a musical note symbol). But typing a sequence
			// of \u266a chars without a preceding \u2666 just works.
			//
			// To fix both these problems (and possibly still undiscovered
			// variations), I'm now extending the workaround to all characters
			// that are typed via a key combination that includes GRAPH.
			//
			// On machines where GRAPH is a lock key, GRAPH is not in
			// modMask (the lock is already on at this point), but the same
			// problem occurs with SHIFT + the other key. So: when the
			// character needs GRAPH, first press all (non-lock) modifiers,
			// and only then the other key.
			if (keyInfo.modMask & KeyInfo::GRAPH_MASK) {
				auto isPressed = [&](auto& key) {
					return (typeKeyMatrix[key.getRow()] & key.getMask()) == 0;
				};
				for (auto [i, mp] : enumerate(modifierPos)) {
					if (((modMask >> i) & 1) && !isPressed(mp)) {
						// modifier not yet pressed ->
						//  first press it before adding the non-modifier key
						releaseMask = TRY_AGAIN;
					}
				}
			}
			// press modifiers
			for (auto [i, mp] : enumerate(modifierPos)) {
				if ((modMask >> i) & 1) {
					typeKeyMatrix[mp.getRow()] &= uint8_t(~mp.getMask());
				}
			}
			if (releaseMask == 0) {
				// press key
				typeKeyMatrix[keyInfo.pos.getRow()] &= uint8_t(~keyInfo.pos.getMask());
			}
		}
	} else {
		typeKeyMatrix[keyInfo.pos.getRow()] |= keyInfo.pos.getMask();
		for (auto [i, mp] : enumerate(modifierPos)) {
			if ((modMask >> i) & 1) {
				typeKeyMatrix[mp.getRow()] |= mp.getMask();
			}
		}
	}
	keysChanged = true;
	return releaseMask;
}

/*
 * Press a lock key. It is used by the 'Insert characters'
 * function that is exposed to the console.
 * The characters are inserted in a separate keyboard matrix, to prevent
 * interference with the keypresses of the user on the MSX itself
 */
void Keyboard::pressLockKeys(uint8_t lockKeysMask, bool down)
{
	for (auto [i, mp] : enumerate(modifierPos)) {
		if ((lockKeysMask >> i) & 1) {
			if (down) {
				// press lock key
				typeKeyMatrix[mp.getRow()] &= uint8_t(~mp.getMask());
			} else {
				// release lock key
				typeKeyMatrix[mp.getRow()] |= mp.getMask();
			}
		}
	}
	keysChanged = true;
}

/*
 * Check if there are common keys in the MSX matrix for
 * two different unicodes.
 * It is used by the 'insert keys' function to determine if it has to wait for
 * a short while after releasing a key (to enter a certain character) before
 * pressing the next key (to enter the next character)
 */
bool Keyboard::commonKeys(unsigned unicode1, unsigned unicode2) const
{
	// get row / mask of key (note: ignore modifier mask)
	const auto& unicodeKeymap = keyboardInfo.getUnicodeKeymap();
	auto keyPos1 = unicodeKeymap.get(unicode1).pos;
	auto keyPos2 = unicodeKeymap.get(unicode2).pos;

	return keyPos1 == keyPos2 && keyPos1.isValid();
}

void Keyboard::debug(const char* format, ...) const
{
	if (keyboardSettings.getTraceKeyPresses()) {
		va_list args;
		va_start(args, format);
		vfprintf(stderr, format, args);
		va_end(args);
	}
}


// class KeyMatrixUpCmd

Keyboard::KeyMatrixUpCmd::KeyMatrixUpCmd(
		CommandController& commandController_,
		StateChangeDistributor& stateChangeDistributor_,
		Scheduler& scheduler_)
	: RecordedCommand(commandController_, stateChangeDistributor_,
		scheduler_, "keymatrixup")
{
}

void Keyboard::KeyMatrixUpCmd::execute(
	std::span<const TclObject> tokens, TclObject& /*result*/, EmuTime /*time*/)
{
	checkNumArgs(tokens, 3, Prefix{1}, "row mask");
	auto& keyboard = OUTER(Keyboard, keyMatrixUpCmd);
	keyboard.processCmd(getInterpreter(), tokens, true);
}

std::string Keyboard::KeyMatrixUpCmd::help(std::span<const TclObject> /*tokens*/) const
{
	return "keymatrixup <row> <bitmask>  release a key in the keyboard matrix\n";
}


// class KeyMatrixDownCmd

Keyboard::KeyMatrixDownCmd::KeyMatrixDownCmd(CommandController& commandController_,
		StateChangeDistributor& stateChangeDistributor_,
		Scheduler& scheduler_)
	: RecordedCommand(commandController_, stateChangeDistributor_,
		scheduler_, "keymatrixdown")
{
}

void Keyboard::KeyMatrixDownCmd::execute(std::span<const TclObject> tokens,
                                         TclObject& /*result*/, EmuTime /*time*/)
{
	checkNumArgs(tokens, 3, Prefix{1}, "row mask");
	auto& keyboard = OUTER(Keyboard, keyMatrixDownCmd);
	keyboard.processCmd(getInterpreter(), tokens, false);
}

std::string Keyboard::KeyMatrixDownCmd::help(std::span<const TclObject> /*tokens*/) const
{
	return "keymatrixdown <row> <bitmask>  press a key in the keyboard matrix\n";
}


// class KeyPositionCmd

Keyboard::KeyPositionCmd::KeyPositionCmd(CommandController& commandController_)
	: Command(commandController_, "msx_key_position")
{
}

void Keyboard::KeyPositionCmd::execute(std::span<const TclObject> tokens, TclObject& result)
{
	checkNumArgs(tokens, Between{1, 2}, Prefix{1}, "?msxkeyname?");

	const auto& keyboardInfo = OUTER(Keyboard, keyPositionCmd).keyboardInfo;

	if (tokens.size() == 1) {
		result.addListElements(std::views::transform(keyboardInfo.getMsxKeyNames(),
			[](MsxKeyName keyName) { return toString(keyName); }));
	} else {
		auto name = tokens[1].getString();
		auto keyName = parseMsxKeyName(name);
		if (!keyName) {
			throw CommandException("Unknown MSX key name: ", name);
		}
		auto pos = keyboardInfo.getMsxKeyPosition(*keyName);
		if (!pos.isValid()) {
			throw CommandException("This machine has no key with name: ", name);
		}
		result.addListElement(pos.getRow());
		result.addListElement(pos.getColumn());
	}
}

std::string Keyboard::KeyPositionCmd::help(std::span<const TclObject> /*tokens*/) const
{
	return "msx_key_position                    Returns a list of all MSX key names\n"
	       "msx_key_position [<msx-key-name>]   Returns a 'row,column' pair indicating the position of the given key in the MSX keyboard matrix\n"
	       "\n"
	       "Example usage:\n"
	       "  lassign [msx_key_position ESCAPE] row column\n"
	       "  keymatrixdown $row [expr {1 << $column}]\n";
}

void Keyboard::KeyPositionCmd::tabCompletion(std::vector<std::string>& tokens) const
{
	const auto& keyboardInfo = OUTER(Keyboard, keyPositionCmd).keyboardInfo;
	completeString(tokens, std::views::transform(keyboardInfo.getMsxKeyNames(),
		[](MsxKeyName keyName) { return toString(keyName); }), false);
}


// class MsxKeyEventQueue

Keyboard::MsxKeyEventQueue::MsxKeyEventQueue(
		Scheduler& scheduler_, Interpreter& interp_)
	: Schedulable(scheduler_)
	, interp(interp_)
{
}

void Keyboard::MsxKeyEventQueue::process_asap(
	EmuTime time, const Event& event)
{
	// A pending sync point processes the event (see processFront()).
	bool processImmediately = eventQueue.empty() && !isPending();
	eventQueue.push_back(event);
	if (processImmediately) {
		processFront(time, false);
	}
}

void Keyboard::MsxKeyEventQueue::clear()
{
	eventQueue.clear();
	removeSyncPoint();
}

void Keyboard::MsxKeyEventQueue::executeUntil(EmuTime time)
{
	// No event came in while waiting, see processFront().
	if (eventQueue.empty()) return;
	processFront(time, true);
}

void Keyboard::MsxKeyEventQueue::processFront(EmuTime time, bool late)
{
	// Get oldest event from the queue and process it
	const Event& event = eventQueue.front();
	auto& keyboard = OUTER(Keyboard, msxKeyEventQueue);
	bool insertCodeKanaRelease = keyboard.processQueuedEvent(event, time);

	if (insertCodeKanaRelease) {
		// The processor pressed the CODE/KANA key
		// Schedule a CODE/KANA release event, to be processed
		// before any of the other events in the queue (see
		// isCodeKanaRelease()). It goes via the queue to keep the
		// order of the events, and so that it is recorded in replays.
		// The right ALT key is only a marker here: without a scancode
		// this event can't be taken for a host key release, it releases
		// the CODE/KANA key directly, not via the key mapping.
		eventQueue.emplace_front(KeyUpEvent::create(SDLK_RALT));
	} else {
		// The event has been completely processed. Delete it from the queue
		if (!eventQueue.empty()) {
			bool releaseText = (getType(event) == EventType::KEY_DOWN) &&
			                   isTextWithoutKey(get_event<KeyEvent>(event));
			eventQueue.pop_front(); // invalidates 'event'
			if (releaseText) {
				// The host never releases text without a key, so
				// schedule a release ourselves, to be processed before
				// any of the other events in the queue. Like the key
				// release of a key without scancode, it releases the
				// character that was pressed for it.
				eventQueue.emplace_front(KeyUpEvent::create(SDLK_UNKNOWN));
			}
		} else {
			// it's possible clear() has been called
			// (indirectly from keyboard.processQueuedEvent())
		}
	}

	if (!eventQueue.empty() || late) {
		// Process the next event 1/15s from now. After an event that
		// was processed later than it came in, also when the next one
		// comes in only after this one: otherwise both could be
		// processed almost at the same time, too short for the MSX
		// to see them (e.g. a key press and its release).
		setSyncPoint(time + EmuDuration::hz(15));
	}
}


// class KeyInserter

Keyboard::KeyInserter::KeyInserter(
		CommandController& commandController_,
		StateChangeDistributor& stateChangeDistributor_,
		Scheduler& scheduler_)
	: RecordedCommand(commandController_, stateChangeDistributor_,
		scheduler_, "type_via_keyboard")
	, Schedulable(scheduler_)
{
}

void Keyboard::KeyInserter::execute(
	std::span<const TclObject> tokens, TclObject& /*result*/, EmuTime /*time*/)
{
	checkNumArgs(tokens, AtLeast{2}, "?-release? ?-freq hz? ?-cancel? text");

	bool cancel = false;
	releaseBeforePress = false;
	typingFrequency = 15;
	std::array info = {
		flagArg("-cancel", cancel),
		flagArg("-release", releaseBeforePress),
		valueArg("-freq", typingFrequency),
	};
	auto arguments = parseTclArgs(getInterpreter(), tokens.subspan(1), info);

	if (typingFrequency <= 0) {
		throw CommandException("Wrong argument for -freq (should be a positive number)");
	}
	if (cancel) {
		text_utf8.clear();
		return;
	}

	if (arguments.size() != 1) throw SyntaxError();

	type(arguments[0].getString());
}

std::string Keyboard::KeyInserter::help(std::span<const TclObject> /*tokens*/) const
{
	return "Type a string in the emulated MSX.\n"
	       "Use -release to make sure the keys are always released before typing new ones (necessary for some game input routines, but in general, this means typing is twice as slow).\n"
	       "Use -freq to tweak how fast typing goes and how long the keys will be pressed (and released in case -release was used). Keys will be typed at the given frequency and will remain pressed/released for 1/freq seconds\n"
	       "Use -cancel to cancel a (long) in-progress type command.";
}

void Keyboard::KeyInserter::tabCompletion(std::vector<std::string>& tokens) const
{
	using namespace std::literals;
	static constexpr std::array options = {"-release"sv, "-freq"sv};
	completeString(tokens, options);
}

void Keyboard::KeyInserter::type(std::string_view str)
{
	if (str.empty()) {
		return;
	}
	auto& keyboard = OUTER(Keyboard, keyTypeCmd);
	oldLocksOn = keyboard.getLocksOn();
	if (text_utf8.empty()) {
		keyboard.typeLockTries = 0;
		reschedule(getCurrentTime());
	}
	text_utf8.append(str.data(), str.size());
}

void Keyboard::KeyInserter::executeUntil(EmuTime time)
{
	auto& keyboard = OUTER(Keyboard, keyTypeCmd);
	if (lockKeysMask != 0) {
		// release CAPS, GRAPH and/or Code/Kana Lock keys
		keyboard.pressLockKeys(lockKeysMask, false);
		if (keyboard.typeLockHold != EmuDuration::zero()) {
			// see getTypeLockHold()
			lockKeysMask = 0;
			reschedule(time);
			return;
		}
	}
	if (releaseLast) {
		keyboard.pressAscii(last, false); // release previous character
	}
	if (text_utf8.empty()) {
		releaseLast = false;
		uint8_t locks = keyboard.getLocksOn();
		keyboard.debug("Restoring locks: %02X -> %02X\n", locks, oldLocksOn);
		uint8_t diff = (oldLocksOn ^ locks) & keyboard.getLockMods();
		if (keyboard.typeLockTries >= MAX_TYPE_LOCK_TRIES) {
			keyboard.debug("Giving up restoring locks\n");
			diff = 0;
		}
		lockKeysMask = diff;
		if (diff != 0) {
			// press CAPS, GRAPH and/or Code/Kana Lock keys
			++keyboard.typeLockTries;
			keyboard.locksOn ^= uint8_t(diff & ~keyboard.getBiosLockMask());
			keyboard.pressLockKeys(diff, true);
			rescheduleAfterLockPress(time);
		}
		return;
	}

	try {
		auto it = begin(text_utf8);
		unsigned current = utf8::next(it, end(text_utf8));
		if (releaseLast && (releaseBeforePress || keyboard.commonKeys(last, current))) {
			// There are common keys between previous and current character
			// Do not immediately press again but give MSX the time to notice
			// that the keys have been released
			releaseLast = false;
		} else {
			// All keys in current char differ from previous char. The new keys
			// can immediately be pressed
			bool mayToggleLocks = keyboard.typeLockTries < MAX_TYPE_LOCK_TRIES;
			lockKeysMask = keyboard.pressAscii(current, true, mayToggleLocks);
			if (lockKeysMask == 0) {
				last = current;
				releaseLast = true;
				text_utf8.erase(begin(text_utf8), it);
				keyboard.typeLockTries = 0;
			} else if (lockKeysMask & TRY_AGAIN) {
				lockKeysMask &= ~TRY_AGAIN;
				releaseLast = false;
			} else {
				// pressed lock keys
				++keyboard.typeLockTries;
				if (releaseBeforePress) {
					releaseLast = true;
				}
				rescheduleAfterLockPress(time);
				return;
			}
		}
		reschedule(time);
	} catch (std::exception&) {
		// utf8 encoding error
		text_utf8.clear();
	}
}

void Keyboard::KeyInserter::reschedule(EmuTime time)
{
	setSyncPoint(time + EmuDuration::hz(typingFrequency));
}

void Keyboard::KeyInserter::rescheduleAfterLockPress(EmuTime time)
{
	// see getTypeLockHold()
	const auto& keyboard = OUTER(Keyboard, keyTypeCmd);
	setSyncPoint(time + std::max(EmuDuration::hz(typingFrequency),
	                             keyboard.typeLockHold));
}


// Commands for conversion between msxcode <-> unicode.

Keyboard::Msxcode2UnicodeCmd::Msxcode2UnicodeCmd(CommandController& commandController_)
	: Command(commandController_, "msxcode2unicode")
{
}

void Keyboard::Msxcode2UnicodeCmd::execute(std::span<const TclObject> tokens, TclObject& result)
{
	checkNumArgs(tokens, Between{2, 3}, "msx-string ?fallback?");

	auto& interp = getInterpreter();
	const auto& keyboard = OUTER(Keyboard, msxcode2UnicodeCmd);
	const auto& msxChars = keyboard.keyboardInfo.getMsxChars();

	auto msx = tokens[1].getBinary(getInterpreter());
	auto fallback = [&] -> std::function<uint32_t(uint8_t)> {
		if (tokens.size() < 3) {
			// If no fallback is given use space as replacement character
			return [](uint8_t) { return uint32_t(' '); };
		} else if (auto i = tokens[2].getOptionalInt()) {
			// If an integer is given use that as a unicode character number
			return [i = *i](uint8_t) { return uint32_t(i); };
		} else {
			// Otherwise use the given string as the name of a Tcl proc,
			// That proc is (possibly later) invoked with a msx-character as input,
			// and it should return the replacement unicode character number.
			return [&](uint8_t m) {
				TclObject cmd{TclObject::MakeListTag{}, tokens[2], m};
				return uint32_t(cmd.executeCommand(interp).getInt(interp));
			};
		}
	}();

	result = msxChars.msxToUtf8(msx, fallback);
}

std::string Keyboard::Msxcode2UnicodeCmd::help(std::span<const TclObject> /*tokens*/) const
{
	return "msxcode2unicode <msx-string> [<fallback>]\n"
	       "returns a unicode string converted from an MSX-string, i.e. a string based on\n"
	       "MSX character codes.\n"
	       "The optional fallback used for each character that cannot be mapped for the\n"
	       "current MSX model can be:\n"
	       "- omitted: then space will be used as fallback character.\n"
	       "- an integer number: then this number will be used as unicode point to be the\n"
	       "  the fallback character.\n"
	       "- a Tcl proc, which expects one input character and must return one unicode\n"
	       "  point.";
}


Keyboard::Unicode2MsxcodeCmd::Unicode2MsxcodeCmd(CommandController& commandController_)
	: Command(commandController_, "unicode2msxcode")
{
}

void Keyboard::Unicode2MsxcodeCmd::execute(std::span<const TclObject> tokens, TclObject& result)
{
	checkNumArgs(tokens, Between{2, 3}, "unicode-string ?fallback?");

	auto& interp = getInterpreter();
	const auto& keyboard = OUTER(Keyboard, unicode2MsxcodeCmd);
	const auto& msxChars = keyboard.keyboardInfo.getMsxChars();

	const auto& unicode = tokens[1].getString();
	auto fallback = [&] -> std::function<uint8_t(uint32_t)> {
		if (tokens.size() < 3) {
			// If no fallback is given use space as replacement character
			return [](uint32_t) { return uint8_t(' '); };
		} else if (auto i = tokens[2].getOptionalInt()) {
			// If an integer is given use that as a MSX character number
			return [i = *i](uint32_t) { return uint8_t(i); };
		} else {
			// Otherwise use the given string as the name of a Tcl proc,
			// That proc is (possibly later) invoked with a unicode character as
			// input, and it should return the replacement MSX character number.
			return [&](uint32_t u) {
				TclObject cmd{TclObject::MakeListTag{}, tokens[2], u};
				return uint8_t(cmd.executeCommand(interp).getInt(interp));
			};
		}
	}();

	result = msxChars.utf8ToMsx(unicode, fallback);
}

std::string Keyboard::Unicode2MsxcodeCmd::help(std::span<const TclObject> /*tokens*/) const
{
	return "unicode2msxcode <unicode-string> [<fallback>]\n"
	       "returns an MSX string, i.e. a string based on MSX character codes, converted\n"
	       "from a unicode string.\n"
	       "The optional fallback used for each character that cannot be mapped for the\n"
	       "current MSX model can be:\n"
	       "- omitted: then space will be used as fallback character.\n"
	       "- an integer number: then this number will be used as MSX character number to\n"
	       "  to be the fallback character.\n"
	       "- a Tcl proc, which expects one input character and must return one MSX\n"
	       "  character number.";
}


/*
 * class CapsLockAligner
 *
 * It is used to align MSX CAPS lock status with the host CAPS lock status
 * during the reset of the MSX or after the openMSX window regains focus.
 *
 * It listens to the 'BOOT' event and schedules the real alignment
 * 2 seconds later. Reason is that it takes a while before the MSX
 * reset routine starts monitoring the MSX keyboard.
 *
 * For focus regain, the alignment is done immediately.
 */
Keyboard::CapsLockAligner::CapsLockAligner(
		EventDistributor& eventDistributor_,
		Scheduler& scheduler_)
	: Schedulable(scheduler_)
	, eventDistributor(eventDistributor_)
{
	for (auto type : {EventType::BOOT, EventType::WINDOW}) {
		eventDistributor.registerEventListener(type,  *this);
	}
}

Keyboard::CapsLockAligner::~CapsLockAligner()
{
	for (auto type : {EventType::WINDOW, EventType::BOOT}) {
		eventDistributor.unregisterEventListener(type,  *this);
	}
}

bool Keyboard::CapsLockAligner::signalEvent(const Event& event)
{
	if constexpr (!SANE_CAPSLOCK_BEHAVIOR) {
		// don't even try
		return false;
	}

	if (state == IDLE) {
		EmuTime time = getCurrentTime();
		std::visit(overloaded{
			[&](const WindowEvent& e) {
				if (e.isMainWindow()) {
					const auto& evt = e.getSdlWindowEvent();
					if (evt.type == one_of(SDL_EVENT_WINDOW_FOCUS_GAINED, SDL_EVENT_WINDOW_FOCUS_LOST)) {
						alignCapsLock(time);
					}
				}
			},
			[&](const BootEvent&) {
				state = MUST_ALIGN_CAPSLOCK;
				setSyncPoint(time + EmuDuration::sec(2)); // 2s (MSX time)
			},
			[](const EventBase&) {
				// correct but causes excessive clang compile-time
				// UNREACHABLE;
			}
		}, event);
	}
	return false;
}

void Keyboard::CapsLockAligner::alignAt(EmuTime time)
{
	if constexpr (!SANE_CAPSLOCK_BEHAVIOR) return;
	if (state != IDLE) return;
	state = MUST_ALIGN_CAPSLOCK;
	setSyncPoint(time);
}

void Keyboard::CapsLockAligner::executeUntil(EmuTime time)
{
	switch (state) {
		case MUST_ALIGN_CAPSLOCK:
			alignCapsLock(time);
			break;
		case MUST_DISTRIBUTE_KEY_RELEASE: {
			auto& keyboard = OUTER(Keyboard, capsLockAligner);
			auto event = KeyUpEvent::create(SDLK_CAPSLOCK);
			keyboard.msxEventDistributor.distributeEvent(event, time);
			state = IDLE;
			break;
		}
		default:
			UNREACHABLE;
	}
}

/*
 * Align MSX caps lock state with host caps lock state
 * WARNING: This function assumes that the MSX will see and
 *          process the caps lock key press.
 *          If MSX misses the key press for whatever reason (e.g.
 *          interrupts are disabled), the caps lock state in this
 *          module will mismatch with the real MSX caps lock state
 * TODO: Find a solution for the above problem. For example by monitoring
 *       the MSX caps-lock LED state.
 */
void Keyboard::CapsLockAligner::alignCapsLock(EmuTime time)
{
	bool hostCapsLockOn = ((SDL_GetModState() & SDL_KMOD_CAPS) != 0);
	auto& keyboard = OUTER(Keyboard, capsLockAligner);
	if (bool(keyboard.getLocksOn() & KeyInfo::CAPS_MASK) != hostCapsLockOn) {
		keyboard.debug("Resyncing host and MSX CAPS lock\n");
		// note: send out another event iso directly calling
		// processCapslockEvent() because we want this to be recorded
		auto event = KeyDownEvent::create(SDLK_CAPSLOCK);
		keyboard.msxEventDistributor.distributeEvent(event, time);
		keyboard.debug("Sending fake CAPS release\n");
		state = MUST_DISTRIBUTE_KEY_RELEASE;
		setSyncPoint(time + EmuDuration::hz(10)); // 0.1s (MSX time)
	} else {
		state = IDLE;
	}
}

#if defined(_WIN32)
// class ImeManager

/*  FOR WINDOWS:
 *  To work around a Japanese keyboard Kanji mode bug. (Multi-character
 *	input makes a keydown event without keyrelease message.)
 */
Keyboard::ImeManager::ImeManager(
		EventDistributor& eventDistributor_)
	: eventDistributor(eventDistributor_)
{
	eventDistributor.registerEventListener(EventType::WINDOW, *this);
	eventDistributor.registerEventListener(EventType::TEXT_INPUT_STARTED, *this);
	hImc = 0;
}

Keyboard::ImeManager::~ImeManager()
{
	eventDistributor.unregisterEventListener(EventType::TEXT_INPUT_STARTED, *this);
	eventDistributor.unregisterEventListener(EventType::WINDOW, *this);
}

/*
 *  disable IME at msx window.
 *  -> SDL_EVENT_WINDOW_FOCUS_GAINED : IME OFF
 *  -> text input (re)started        : IME OFF (SDL3 enables the IME when
 *                                     text input is started)
 */
bool Keyboard::ImeManager::signalEvent(const Event& event)
{
	auto getWindow = [] -> HWND {
		auto* window = SDL_GetWindowFromID(WindowEvent::getMainWindowId());
		if (!window) return nullptr;
		return static_cast<HWND>(SDL_GetPointerProperty(
			SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
	};
	auto disableIme = [&] {
		auto& keyboard = OUTER(Keyboard, imeManager);
		if (keyboard.keyboardSettings.getDisableIME()) {
			if (auto hwnd = getWindow()) {
				// keep the original context when the IME is already disabled
				if (auto prev = ::ImmAssociateContext(hwnd, 0)) hImc = prev;
			}
		}
	};

	std::visit(overloaded{
		[&](const WindowEvent& e) {
			if (e.isMainWindow()) {
				const auto& evt = e.getSdlWindowEvent();
				if (evt.type == SDL_EVENT_WINDOW_FOCUS_GAINED) {
					// disable IME when focus is gained
					disableIme();
				}
				else if (evt.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
					auto hwnd = getWindow();
					if (hwnd && hImc) {
						hImc = ::ImmAssociateContext(hwnd, hImc);
					}
				}
			}
		},
		[&](const TextInputStartedEvent&) {
			disableIme();
		},
		[](const EventBase&) { UNREACHABLE; }
	}, event);

	return false;
}
#endif

// class KeybDebuggable

Keyboard::KeybDebuggable::KeybDebuggable(MSXMotherBoard& motherBoard_)
	: SimpleDebuggable(motherBoard_, "keymatrix", "MSX Keyboard Matrix",
	                   KeyMatrixPosition::NUM_ROWS)
{
}

uint8_t Keyboard::KeybDebuggable::read(unsigned address)
{
	const auto& keyboard = OUTER(Keyboard, keybDebuggable);
	return keyboard.getKeys()[address];
}

void Keyboard::KeybDebuggable::readBlock(unsigned start, std::span<uint8_t> output)
{
	const auto& keyboard = OUTER(Keyboard, keybDebuggable);
	copy_to_range(keyboard.getKeys().subspan(start, output.size()), output);
}

void Keyboard::KeybDebuggable::write(unsigned /*address*/, uint8_t /*value*/)
{
	// ignore
}


template<typename Archive>
void Keyboard::KeyInserter::serialize(Archive& ar, unsigned /*version*/)
{
	ar.template serializeBase<Schedulable>(*this);
	ar.serialize("text", text_utf8,
	             "last", last,
	             "lockKeysMask", lockKeysMask,
	             "releaseLast", releaseLast);

	bool oldCodeKanaLockOn, oldGraphLockOn, oldCapsLockOn;
	if constexpr (!Archive::IS_LOADER) {
		oldCodeKanaLockOn = oldLocksOn & KeyInfo::CODE_MASK;
		oldGraphLockOn = oldLocksOn & KeyInfo::GRAPH_MASK;
		oldCapsLockOn = oldLocksOn & KeyInfo::CAPS_MASK;
	}
	ar.serialize("oldCodeKanaLockOn", oldCodeKanaLockOn,
	             "oldGraphLockOn",    oldGraphLockOn,
	             "oldCapsLockOn",     oldCapsLockOn);
	if constexpr (Archive::IS_LOADER) {
		oldLocksOn = (oldCodeKanaLockOn ? KeyInfo::CODE_MASK : 0)
		           | (oldGraphLockOn ? KeyInfo::GRAPH_MASK : 0)
		           | (oldCapsLockOn ? KeyInfo::CAPS_MASK : 0);
	}
}

// version 1: Initial version: {userKeyMatrix, dynKeymap, msxModifiers,
//            msxKeyEventQueue} was intentionally not serialized. The reason
//            was that after a loadstate, you want the MSX keyboard to reflect
//            the state of the host keyboard. So any pressed MSX keys from the
//            time the savestate was created are cleared.
// version 2: For reverse-replay it is important that snapshots contain the
//            full state of the MSX keyboard, so now we do serialize it.
// version 3: split cmdKeyMatrix into cmdKeyMatrix + typeKeyMatrix
// version 4: changed 'dynKeymap' to 'lastUnicodeForKeycode'
// version 5: changed 'lastUnicodeForKeycode' to 'lastUnicodeForScancode'
// TODO Is the assumption in version 1 correct (clear keyb state on load)?
//      If it is still useful for 'regular' loadstate, then we could implement
//      it by explicitly clearing the keyb state from the actual loadstate
//      command. (But let's only do this when experience shows it's really
//      better).
template<typename Archive>
void Keyboard::serialize(Archive& ar, unsigned version)
{
	ar.serialize("keyTypeCmd", keyTypeCmd,
	             "cmdKeyMatrix", cmdKeyMatrix);
	if (ar.versionAtLeast(version, 3)) {
		ar.serialize("typeKeyMatrix", typeKeyMatrix);
	} else {
		typeKeyMatrix = cmdKeyMatrix;
	}

	bool msxCapsLockOn, msxCodeKanaLockOn, msxGraphLockOn;
	if constexpr (!Archive::IS_LOADER) {
		msxCapsLockOn = locksOn & KeyInfo::CAPS_MASK;
		msxCodeKanaLockOn = locksOn & KeyInfo::CODE_MASK;
		msxGraphLockOn = locksOn & KeyInfo::GRAPH_MASK;
	}
	ar.serialize("msxCapsLockOn",     msxCapsLockOn,
	             "msxCodeKanaLockOn", msxCodeKanaLockOn,
	             "msxGraphLockOn",    msxGraphLockOn);
	if constexpr (Archive::IS_LOADER) {
		// The BIOS keeps some of these lock states itself (and older
		// savestates contain them too), see getBiosLockMask().
		locksOn = (msxCapsLockOn ? KeyInfo::CAPS_MASK : 0)
		        | (msxCodeKanaLockOn ? KeyInfo::CODE_MASK : 0)
		        | (msxGraphLockOn ? KeyInfo::GRAPH_MASK : 0);
		locksOn &= uint8_t(~getBiosLockMask());
	}

	if (ar.versionAtLeast(version, 2)) {
		ar.serialize("userKeyMatrix",    userKeyMatrix,
		             "msxmodifiers",     msxModifiers,
		             "msxKeyEventQueue", msxKeyEventQueue);
	}
	if (ar.versionAtLeast(version, 5)) {
		ar.serialize("lastUnicodeForScancode", lastUnicodeForScancode);
	}
	else if (ar.versionAtLeast(version, 4)) {
		// convert keycode to scancode
		std::vector<std::pair<SDL_Keycode, uint32_t> > lastUnicodeForKeycode;
		ar.serialize("lastUnicodeForKeycode", lastUnicodeForKeycode);
		lastUnicodeForScancode.clear();
		for (const auto& [keyCode, unicode] : lastUnicodeForKeycode) {
			auto scanCode = SDL_GetScancodeFromKey(keyCode, nullptr);
			lastUnicodeForScancode.emplace_back(scanCode, unicode);
		}
	} else {
		// We can't (easily) reconstruct 'lastUnicodeForKeycode' from
		// 'dynKeymap'. Usually this won't cause problems. E.g.
		// typically you aren't typing at the same time that you create
		// a savestate. For replays it might matter, though usually
		// replays are about games, and typing in games is rare (for
		// cursors and space this isn't needed).
		//
		// So, at least for now, it's fine to not reconstruct this data.
	}
	// don't serialize hostKeyMatrix

	if constexpr (Archive::IS_LOADER) {
		// force recalculation of keyMatrix
		keysChanged = true;
		// (not serialized, like hostKeyMatrix)
		charInfoOfHeldHostKeys.clear();
	}
}
INSTANTIATE_SERIALIZE_METHODS(Keyboard);

template<typename Archive>
void Keyboard::MsxKeyEventQueue::serialize(Archive& ar, unsigned /*version*/)
{
	ar.template serializeBase<Schedulable>(*this);

	// serialization of deque<Event> is not directly
	// supported by the serialization framework (main problem is the
	// constness, collections of shared_ptr to polymorphic objects are
	// not a problem). Worked around this by serializing the events in
	// ascii format. (In all practical cases this queue will anyway be
	// empty or contain very few elements).
	//ar.serialize("eventQueue", eventQueue);
	std::vector<std::string> eventStrs;
	if constexpr (!Archive::IS_LOADER) {
		eventStrs = to_vector(std::views::transform(
			eventQueue, [](const auto& e) { return toString(e); }));
	}
	ar.serialize("eventQueue", eventStrs);
	if constexpr (Archive::IS_LOADER) {
		assert(eventQueue.empty());
		for (const auto& s : eventStrs) {
			eventQueue.push_back(
				InputEventFactory::createInputEvent(s, interp));
		}
	}
}
INSTANTIATE_SERIALIZE_METHODS(Keyboard::MsxKeyEventQueue);

} // namespace openmsx
