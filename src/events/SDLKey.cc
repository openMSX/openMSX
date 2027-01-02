#include "SDLKey.hh"

#include "StringOp.hh"
#include "one_of.hh"
#include "ranges.hh"
#include "utf8_unchecked.hh"

#include <algorithm>
#include <array>
#include <iterator>

namespace openmsx {

// We prefer to use 'SDL_GetKeyFromName()' to translate a name into a Keycode.
// That way when new keys are added to SDL, these immediately work in openMSX.
// In the past we had our own mapping, and to keep backwards compatible (e.g.
// because key-names can end up in settings.xml) we retain (part of) that old
// mapping.
static SDL_Keycode getKeyFromOldOpenmsxName(std::string_view name)
{
	// These (old) openMSX names are the same in SDL2. Except for
	// capitalization (e.g. "PAGEUP" vs "PageUp"), but we anyway
	// do a case-insensitive search.
	// "0", "1", "2", "3", "4", "5", "6", "7", "8", "9",
	// "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M",
	// "N", "O", "P", "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z",
	// "RETURN", "ESCAPE", "BACKSPACE", "TAB", "SPACE", "CAPSLOCK",
	// "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9",
	// "F10", "F11", "F12", "F13", "F14", "F15", "F16", "F17",
	// "F18", "F19", "F20", "F21", "F22", "F23", "F24",
	// "SCROLLLOCK", "PAUSE", "INSERT", "HOME", "PAGEUP", "DELETE",
	// "END", "PAGEDOWN", "RIGHT", "LEFT", "DOWN", "UP", "NUMLOCK",
	// "POWER", "HELP", "MENU", "UNDO", "SYSREQ", "CLEAR",

	// These (old) openMSX names are no longer supported:
	// "ZENKAKU_HENKAKU": SDL reports this key as the GRAVE scancode and
	//    it never gets released, so it's ignored (see Keyboard.cc).
	// "HIRAGANA_KATAKANA": SDL has no keycode for it (scancode
	//    International 2), and it never gets released either.

	struct M {
		std::string_view name;
		SDL_Keycode code;
	};
	static constexpr std::array unsortedMap = {
		// Old openMSX name, SDL-key-code, new SDL2 name
		M{"EXCLAIM",     SDLK_EXCLAIM},     // !
		M{"QUOTEDBL",    SDLK_DBLAPOSTROPHE}, // "
		M{"HASH",        SDLK_HASH},        // #
		M{"DOLLAR",      SDLK_DOLLAR},      // $
		M{"AMPERSAND",   SDLK_AMPERSAND},   // &
		M{"QUOTE",       SDLK_APOSTROPHE},  // '
		M{"LEFTPAREN",   SDLK_LEFTPAREN},   // (
		M{"RIGHTPAREN",  SDLK_RIGHTPAREN},  // )
		M{"ASTERISK",    SDLK_ASTERISK},    // *
		M{"PLUS",        SDLK_PLUS},        // +
		M{"COMMA",       SDLK_COMMA},       // ,
		M{"MINUS",       SDLK_MINUS},       // -
		M{"PERIOD",      SDLK_PERIOD},      // .
		M{"SLASH",       SDLK_SLASH},       // /
		M{"COLON",       SDLK_COLON},       // :
		M{"SEMICOLON",   SDLK_SEMICOLON},   // ;
		M{"LESS",        SDLK_LESS},        // <
		M{"EQUALS",      SDLK_EQUALS},      // =
		M{"GREATER",     SDLK_GREATER},     // >
		M{"QUESTION",    SDLK_QUESTION},    // ?
		M{"AT",          SDLK_AT},          // @
		M{"LEFTBRACKET", SDLK_LEFTBRACKET}, // [
		M{"BACKSLASH",   SDLK_BACKSLASH},   //
		M{"RIGHTBRACKET",SDLK_RIGHTBRACKET},// ]
		M{"CARET",       SDLK_CARET},       // ^
		M{"UNDERSCORE",  SDLK_UNDERSCORE},  // _
		M{"BACKQUOTE",   SDLK_GRAVE},       // `
		M{"PRINT",       SDLK_PRINTSCREEN}, // PrintScreen
		M{"SCROLLOCK",   SDLK_SCROLLLOCK},  // ScrollLock   backwards compat for typo
		M{"KP_DIVIDE",   SDLK_KP_DIVIDE},   // Keypad /
		M{"KP_MULTIPLY", SDLK_KP_MULTIPLY}, // Keypad *
		M{"KP_MINUS",    SDLK_KP_MINUS},    // Keypad -
		M{"KP_PLUS",     SDLK_KP_PLUS},     // Keypad +
		M{"KP_ENTER",    SDLK_KP_ENTER},    // Keypad Enter
		M{"KP0",         SDLK_KP_0},        // Keypad 0
		M{"KP1",         SDLK_KP_1},        // Keypad 1
		M{"KP2",         SDLK_KP_2},        // Keypad 2
		M{"KP3",         SDLK_KP_3},        // Keypad 3
		M{"KP4",         SDLK_KP_4},        // Keypad 4
		M{"KP5",         SDLK_KP_5},        // Keypad 5
		M{"KP6",         SDLK_KP_6},        // Keypad 6
		M{"KP7",         SDLK_KP_7},        // Keypad 7
		M{"KP8",         SDLK_KP_8},        // Keypad 8
		M{"KP9",         SDLK_KP_9},        // Keypad 9
		M{"KP_PERIOD",   SDLK_KP_PERIOD},   // Keypad .
		M{"KP_EQUALS",   SDLK_KP_EQUALS},   // Keypad =
		M{"LCTRL",       SDLK_LCTRL},       // Left Ctrl
		M{"LSHIFT",      SDLK_LSHIFT},      // Left Shift
		M{"LALT",        SDLK_LALT},        // Left Alt
		M{"LSUPER",      SDLK_LGUI},        // Left GUI     Left "Windows" key
		M{"RCTRL",       SDLK_RCTRL},       // Right Ctrl
		M{"RSHIFT",      SDLK_RSHIFT},      // Right Shift
		M{"RALT",        SDLK_RALT},        // Right Alt
		M{"RSUPER",      SDLK_RGUI},        // Right GUI    Right "Windows" key
		M{"RMODE",       SDLK_MODE},        // ModeSwitch   "Alt Gr" key
		M{"BACK",        SDLK_AC_BACK},     // AC Back      e.g. Android back button
		M{"HENKAN_MODE", SDLK_HENKAN},      // Henkan       (Japanese keyboards)

		// SDL2 names of keys that were renamed in SDL3 (the search is
		// case-insensitive, but this table must be sorted in uppercase)
		// (other SDL2 keys like "WWW" and "Mail" don't exist anymore in SDL3)
		M{"AUDIONEXT",        SDLK_MEDIA_NEXT_TRACK},     // AudioNext
		M{"AUDIOPREV",        SDLK_MEDIA_PREVIOUS_TRACK}, // AudioPrev
		M{"AUDIOSTOP",        SDLK_MEDIA_STOP},           // AudioStop
		M{"AUDIOPLAY",        SDLK_MEDIA_PLAY},           // AudioPlay
		M{"AUDIOMUTE",        SDLK_MUTE},                 // AudioMute
		M{"AUDIOREWIND",      SDLK_MEDIA_REWIND},         // AudioRewind
		M{"AUDIOFASTFORWARD", SDLK_MEDIA_FAST_FORWARD},   // AudioFastForward
	};
	static constexpr auto map = []{
		auto result = unsortedMap;
		std::ranges::sort(result, {}, &M::name);
		return result;
	}();

	if (const auto* p = binary_find(map, name, StringOp::caseless{}, &M::name)) {
		return p->code;
	}
	return SDLK_UNKNOWN;
}

// A name that consists of a single (UTF-8 encoded) character is the keycode
// of that character itself (with 'A'-'Z' mapped to 'a'-'z'). This is how
// SDL2's 'SDL_GetKeyFromName()' handles such names. SDL3 instead maps the
// character to the key that produces it on the current keyboard layout (e.g.
// "@" becomes "2" on a US layout). Key names end up in settings.xml, so we
// handle this case ourselves.
static std::optional<SDL_Keycode> getKeyFromSingleCharName(std::string_view name)
{
	if (name.empty()) return {};
	auto lead = uint8_t(name[0]);
	if (auto len = utf8::sequence_length(lead); len > 1) {
		if (name.size() != len) return {};
		const char* it = name.data();
		return SDL_Keycode(utf8::unchecked::next(it));
	}
	if (name.size() != 1) return {};
	return SDL_Keycode(('A' <= lead && lead <= 'Z') ? (lead - 'A' + 'a') : lead);
}

// Keys for which SDL has no keycode, and thus no name that it can parse back
// (see SDLKey::keycodeOrFromScancode()). Only called when SDL_GetKeyFromName()
// didn't find a keycode.
static SDL_Keycode getKeyWithoutSdlKeycode(zstring_view name)
{
	// Our own names for some of them, see toString()
	StringOp::casecmp cmp;
	if (cmp(name, "HENKAN"))   return SDLK_HENKAN;
	if (cmp(name, "MUHENKAN")) return SDLK_MUHENKAN;

	// The SDL name of the scancode, e.g. "International 1"
	return SDLKey::keycodeOrFromScancode(SDLK_UNKNOWN, SDL_GetScancodeFromName(name.c_str()));
}

SDL_Keycode SDLKey::keycodeFromString(zstring_view name)
{
	if (auto key = getKeyFromSingleCharName(name)) return *key;

	auto result = SDL_GetKeyFromName(name.c_str());
	// KEEP-SDL2: SDL3 finds the keycode of a name like "Right Alt" via its
	// scancode, on the current keyboard layout. With many layouts on Linux
	// (X11 keysym ISO_Level3_Shift) that gives SDLK_MODE, but the key events
	// of that key have SDLK_RALT (see altGrAsRightAlt() in
	// InputEventGenerator), so a binding to it would never match.
	if ((result == SDLK_MODE) && (SDL_GetScancodeFromName(name.c_str()) == SDL_SCANCODE_RALT)) {
		result = SDLK_RALT;
	}
	if (result == SDLK_UNKNOWN) {
		result = getKeyWithoutSdlKeycode(name);
	}
	if (result == SDLK_UNKNOWN) {
		// for backwards compatibility
		result = getKeyFromOldOpenmsxName(name);
	}
	return result;
}

std::optional<SDLKey> SDLKey::fromString(std::string_view name)
{
	// Some remarks:
	//
	// SDL2 offers the following function to convert a string to a
	// SDL_Keycode.
	//     SDL_Keycode SDL_GetKeyFromName(const char* name)
	// This works for all keys known to SDL2. Meaning we don't have to
	// maintain our own string->key mapping in openMSX.
	//
	// In the past we did have our own mapping. And unfortunately our
	// mapping was not exactly the same as the (new) SDL2 mapping. Some
	// examples:
	//   We named the '=' key "EQUALS". The SDL2 name is simply "=".
	//   We named the '1' on the numeric keypad "KP1", the SDL2 name is "Keypad 1".
	//   Our name "RCTRL" is "Right Ctrl" in SDL2.
	//   Our name "ESCAPE" is "Escape" in SDL2 (different capitalization).
	//   ...
	// (IMHO) The SDL2 names are better (and much more complete), but to
	// maintain backwards compatibility we keep a list of (old) names (for
	// some keys).
	//
	// The 'SDL_GetKeyFromName() function' is only concerned with naming a
	// single key. In openMSX we also want to name key combinations like
	// "A+CTRL" (a single key combined with one or more modifiers). Or
	// "A,Release" to distinguish a key-press from a release. This function
	// extends the SDL2 function to also parse these such annotations.
	//
	// One complication of these annotations are the separator characters
	// between the base-key and the annotations. OpenMSX interprets these
	// three characters as separators:
	//    ,   +   /
	// Unfortunately these three characters can also appear in the new SDL2
	// names. For example:
	//    Keypad ,    Keypad +    Keypad /
	//    or simply ,    +    /
	// Luckily these characters only(?) appear as the last character in the
	// base name, so we can extend our parser to correctly recognize stuff
	// like:
	//     ++CTRL    ,+SHIFT   Keypad /,Release    Shift++

	SDLKey result = SDLKey::create(SDLK_UNKNOWN, SDL_SCANCODE_UNKNOWN, true);

	while (!name.empty()) {
		std::string_view part = [&] {
			auto pos = name.find_first_of(",+/");
			if (pos == std::string_view::npos) {
				// no separator character
				return std::exchange(name, std::string_view{});
			} else if ((pos + 1) == name.size()) {
				// ends with a separator, assume it's part of the name
				return std::exchange(name, std::string_view{});
			} else {
				if (name[pos + 1] == one_of(',', '+', '/')) {
					// next character is also a separator, assume
					// the character at 'pos' is part of the name
					++pos;
				}
				auto r = name.substr(0, pos);
				name.remove_prefix(pos + 1);
				return r;
			}
		}();

		StringOp::casecmp cmp;
		if (cmp(part, "SHIFT")) {
			result.mod |= SDL_KMOD_SHIFT;
		} else if (cmp(part, "CTRL")) {
			result.mod |= SDL_KMOD_CTRL;
		} else if (cmp(part, "ALT")) {
			result.mod |= SDL_KMOD_ALT;
		} else if (cmp(part, "GUI") ||
		           cmp(part, "META")) { // bw-compat
			result.mod |= SDL_KMOD_GUI;
		} else if (cmp(part, "MODE")) {
			result.mod |= SDL_KMOD_MODE;

		} else if (cmp(part, "PRESS")) {
			result.down = true;
		} else if (cmp(part, "RELEASE")) {
			result.down = false;

		} else {
			if (result.keycode != SDLK_UNKNOWN) {
				// more than one non-modifier component is not allowed
				return {};
			}
			result.keycode = keycodeFromString(std::string(part));
			if (result.keycode == SDLK_UNKNOWN) {
				return {};
			}
		}
	}
	if (result.keycode == SDLK_UNKNOWN) {
		return {};
	}
	return result;
}

std::string SDLKey::toString(SDL_Keycode code)
{
	// SDL would name these e.g. "International 4", but can't parse that back
	if (code == SDLK_HENKAN)   return "HENKAN";
	if (code == SDLK_MUHENKAN) return "MUHENKAN";
	// A keycode that is a character is named by that character itself
	// (with 'a'-'z' in uppercase). This is how SDL2's 'SDL_GetKeyName()'
	// names such keys. SDL3 instead uses the character that the key
	// produces together with SHIFT on the current keyboard layout (e.g.
	// an uppercase u-umlaut for the u-umlaut key on a German layout),
	// which can't be converted back to the same keycode. Only use SDL for
	// the other keys.
	if ((0x21 <= code) && (code <= 0x10FFFF) && (code != SDLK_DELETE)) {
		auto cp = uint32_t(('a' <= code && code <= 'z') ? (code - 'a' + 'A') : code);
		std::string result;
		utf8::unchecked::append(cp, std::back_inserter(result));
		return result;
	}
	std::string result = SDL_GetKeyName(code);
	if (result.empty()) result = "unknown";
	return result;
}

std::string SDLKey::toString() const
{
	std::string result = toString(keycode);
	if (mod & SDL_KMOD_CTRL) {
		result += "+CTRL";
	}
	if (mod & SDL_KMOD_SHIFT) {
		result += "+SHIFT";
	}
	if (mod & SDL_KMOD_ALT) {
		result += "+ALT";
	}
	if (mod & SDL_KMOD_GUI) {
		result += "+GUI";
	}
	if (mod & SDL_KMOD_MODE) {
		result += "+MODE";
	}
	if (!down) {
		result += ",RELEASE";
	}
	return result;
}

} // namespace openmsx
