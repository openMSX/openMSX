#include "MsxKeyName.hh"

#include "xrange.hh"

#include <algorithm>
#include <array>
#include <utility>

namespace openmsx {

struct MsxKeyNameInfo {
	MsxKeyName keyName;
	std::string_view str;
};
static constexpr auto msxKeyNameInfo = std::to_array<MsxKeyNameInfo>({
	{MsxKeyName::DIGIT_0,               "0"},
	{MsxKeyName::DIGIT_1,               "1"},
	{MsxKeyName::DIGIT_2,               "2"},
	{MsxKeyName::DIGIT_3,               "3"},
	{MsxKeyName::DIGIT_4,               "4"},
	{MsxKeyName::DIGIT_5,               "5"},
	{MsxKeyName::DIGIT_6,               "6"},
	{MsxKeyName::DIGIT_7,               "7"},
	{MsxKeyName::DIGIT_8,               "8"},
	{MsxKeyName::DIGIT_9,               "9"},
	{MsxKeyName::A,                     "A"},
	{MsxKeyName::A_RING,                "A_RING"},
	{MsxKeyName::A_UMLAUT,              "A_UMLAUT"},
	{MsxKeyName::AE,                    "AE"},
	{MsxKeyName::ASTERISK,              "ASTERISK"},
	{MsxKeyName::AT,                    "AT"},
	{MsxKeyName::B,                     "B"},
	{MsxKeyName::BACKQUOTE,             "BACKQUOTE"},
	{MsxKeyName::BACKSLASH,             "BACKSLASH"},
	{MsxKeyName::BACKSPACE,             "BACKSPACE"},
	{MsxKeyName::BLANK,                 "BLANK"},
	{MsxKeyName::BREAK,                 "BREAK"},
	{MsxKeyName::C,                     "C"},
	{MsxKeyName::C_CEDILLA,             "C_CEDILLA"},
	{MsxKeyName::CANCEL,                "CANCEL"},
	{MsxKeyName::CAPSLOCK,              "CAPSLOCK"},
	{MsxKeyName::CARET,                 "CARET"},
	{MsxKeyName::CLS,                   "CLS"},
	{MsxKeyName::CODE,                  "CODE"},
	{MsxKeyName::COLON,                 "COLON"},
	{MsxKeyName::COMMA,                 "COMMA"},
	{MsxKeyName::COMPUTER,              "COMPUTER"},
	{MsxKeyName::CTRL,                  "CTRL"},
	{MsxKeyName::CUT_LINE,              "CUT_LINE"},
	{MsxKeyName::D,                     "D"},
	{MsxKeyName::DEADKEY1,              "DEADKEY1"},
	{MsxKeyName::DEADKEY2,              "DEADKEY2"},
	{MsxKeyName::DEADKEY3,              "DEADKEY3"},
	{MsxKeyName::DELETE_KEY,            "DELETE"},
	{MsxKeyName::DOLLAR,                "DOLLAR"},
	{MsxKeyName::DOUBLE_QUOTE,          "DOUBLE_QUOTE"},
	{MsxKeyName::DOWN,                  "DOWN"},
	{MsxKeyName::E,                     "E"},
	{MsxKeyName::E_ACUTE,               "E_ACUTE"},
	{MsxKeyName::END_LINE,              "END_LINE"},
	{MsxKeyName::ENG_DIER_S,            "ENG_DIER_S"},
	{MsxKeyName::ENTER,                 "ENTER"},
	{MsxKeyName::ENTER_CR,              "ENTER_CR"},
	{MsxKeyName::EQUALS,                "EQUALS"},
	{MsxKeyName::ESCAPE,                "ESCAPE"},
	{MsxKeyName::EXECUTE,               "EXECUTE"},
	{MsxKeyName::F,                     "F"},
	{MsxKeyName::F1,                    "F1"},
	{MsxKeyName::F2,                    "F2"},
	{MsxKeyName::F3,                    "F3"},
	{MsxKeyName::F4,                    "F4"},
	{MsxKeyName::F5,                    "F5"},
	{MsxKeyName::FUNC,                  "FUNC"},
	{MsxKeyName::G,                     "G"},
	{MsxKeyName::GRAPH,                 "GRAPH"},
	{MsxKeyName::GREATER,               "GREATER"},
	{MsxKeyName::H,                     "H"},
	{MsxKeyName::HASH,                  "HASH"},
	{MsxKeyName::HOLD,                  "HOLD"},
	{MsxKeyName::HOME,                  "HOME"},
	{MsxKeyName::I,                     "I"},
	{MsxKeyName::INS,                   "INS"},
	{MsxKeyName::INSERT,                "INSERT"},
	{MsxKeyName::J,                     "J"},
	{MsxKeyName::K,                     "K"},
	{MsxKeyName::KANA,                  "KANA"},
	{MsxKeyName::L,                     "L"},
	{MsxKeyName::LEFT,                  "LEFT"},
	{MsxKeyName::LEFT_CURLY_BRACKET,    "LEFT_CURLY_BRACKET"},
	{MsxKeyName::LEFT_PAREN,            "LEFT_PAREN"},
	{MsxKeyName::LEFT_SQUARE_BRACKET,   "LEFT_SQUARE_BRACKET"},
	{MsxKeyName::LESS,                  "LESS"},
	{MsxKeyName::LGRAPH,                "LGRAPH"},
	{MsxKeyName::M,                     "M"},
	{MsxKeyName::MINUS,                 "MINUS"},
	{MsxKeyName::N,                     "N"},
	{MsxKeyName::N_TILDE,               "N_TILDE"},
	{MsxKeyName::NUMPAD_0,              "NUMPAD_0"},
	{MsxKeyName::NUMPAD_1,              "NUMPAD_1"},
	{MsxKeyName::NUMPAD_2,              "NUMPAD_2"},
	{MsxKeyName::NUMPAD_3,              "NUMPAD_3"},
	{MsxKeyName::NUMPAD_4,              "NUMPAD_4"},
	{MsxKeyName::NUMPAD_5,              "NUMPAD_5"},
	{MsxKeyName::NUMPAD_6,              "NUMPAD_6"},
	{MsxKeyName::NUMPAD_7,              "NUMPAD_7"},
	{MsxKeyName::NUMPAD_8,              "NUMPAD_8"},
	{MsxKeyName::NUMPAD_9,              "NUMPAD_9"},
	{MsxKeyName::NUMPAD_ASTERISK,       "NUMPAD_ASTERISK"},
	{MsxKeyName::NUMPAD_COMMA,          "NUMPAD_COMMA"},
	{MsxKeyName::NUMPAD_ENTER,          "NUMPAD_ENTER"},
	{MsxKeyName::NUMPAD_EQUALS,         "NUMPAD_EQUALS"},
	{MsxKeyName::NUMPAD_MINUS,          "NUMPAD_MINUS"},
	{MsxKeyName::NUMPAD_PERIOD,         "NUMPAD_PERIOD"},
	{MsxKeyName::NUMPAD_PLUS,           "NUMPAD_PLUS"},
	{MsxKeyName::NUMPAD_SLASH,          "NUMPAD_SLASH"},
	{MsxKeyName::O,                     "O"},
	{MsxKeyName::O_SLASH,               "O_SLASH"},
	{MsxKeyName::O_UMLAUT,              "O_UMLAUT"},
	{MsxKeyName::P,                     "P"},
	{MsxKeyName::PERIOD,                "PERIOD"},
	{MsxKeyName::PI,                    "PI"},
	{MsxKeyName::PIPE,                  "PIPE"},
	{MsxKeyName::PLUS,                  "PLUS"},
	{MsxKeyName::POUND,                 "POUND"},
	{MsxKeyName::PRINT,                 "PRINT"},
	{MsxKeyName::Q,                     "Q"},
	{MsxKeyName::QUESTION,              "QUESTION"},
	{MsxKeyName::QUOTE,                 "QUOTE"},
	{MsxKeyName::R,                     "R"},
	{MsxKeyName::RETURN,                "RETURN"},
	{MsxKeyName::RGRAPH,                "RGRAPH"},
	{MsxKeyName::RIGHT,                 "RIGHT"},
	{MsxKeyName::RIGHT_PAREN,           "RIGHT_PAREN"},
	{MsxKeyName::RIGHT_SQUARE_BRACKET,  "RIGHT_SQUARE_BRACKET"},
	{MsxKeyName::RUS,                   "RUS"},
	{MsxKeyName::S,                     "S"},
	{MsxKeyName::SELECT,                "SELECT"},
	{MsxKeyName::SEMICOLON,             "SEMICOLON"},
	{MsxKeyName::SHIFT,                 "SHIFT"},
	{MsxKeyName::SLASH,                 "SLASH"},
	{MsxKeyName::SPACE,                 "SPACE"},
	{MsxKeyName::SS,                    "SS"},
	{MsxKeyName::STOP,                  "STOP"},
	{MsxKeyName::SUPER_IMPOSE,          "SUPER_IMPOSE"},
	{MsxKeyName::T,                     "T"},
	{MsxKeyName::TAB,                   "TAB"},
	{MsxKeyName::TILDE,                 "TILDE"},
	{MsxKeyName::U,                     "U"},
	{MsxKeyName::U_GRAVE,               "U_GRAVE"},
	{MsxKeyName::U_UMLAUT,              "U_UMLAUT"},
	{MsxKeyName::UP,                    "UP"},
	{MsxKeyName::V,                     "V"},
	{MsxKeyName::VIDEO,                 "VIDEO"},
	{MsxKeyName::W,                     "W"},
	{MsxKeyName::WON,                   "WON"},
	{MsxKeyName::WORD_LEFT,             "WORD_LEFT"},
	{MsxKeyName::WORD_RIGHT,            "WORD_RIGHT"},
	{MsxKeyName::X,                     "X"},
	{MsxKeyName::Y,                     "Y"},
	{MsxKeyName::YEN,                   "YEN"},
	{MsxKeyName::Z,                     "Z"},
});
static_assert(msxKeyNameInfo.size() == std::to_underlying(MsxKeyName::NUM));

// Case-insensitive 'less than' (like StringOp::caseless, but also usable at
// compile time).
static constexpr bool caselessLess(std::string_view s1, std::string_view s2)
{
	auto lower = [](char c) { return (('A' <= c) && (c <= 'Z')) ? char(c - 'A' + 'a') : c; };
	return std::ranges::lexicographical_compare(s1, s2, {}, lower, lower);
}
static_assert([] { // the names are sorted (for parseMsxKeyName()), without duplicates
	for (auto i : xrange(size_t(1), msxKeyNameInfo.size())) {
		if (!caselessLess(msxKeyNameInfo[i - 1].str, msxKeyNameInfo[i].str)) return false;
	}
	return true;
}());
static_assert([] { // the rows are in the order of the enum
	for (auto i : xrange(msxKeyNameInfo.size())) {
		if (std::to_underlying(msxKeyNameInfo[i].keyName) != i) return false;
	}
	return true;
}());

std::string_view toString(MsxKeyName keyName)
{
	return msxKeyNameInfo[std::to_underlying(keyName)].str;
}

std::optional<MsxKeyName> parseMsxKeyName(std::string_view str)
{
	auto it = std::ranges::lower_bound(msxKeyNameInfo, str, caselessLess, &MsxKeyNameInfo::str);
	if ((it == msxKeyNameInfo.end()) || caselessLess(str, it->str)) return {};
	return it->keyName;
}

} // namespace openmsx
