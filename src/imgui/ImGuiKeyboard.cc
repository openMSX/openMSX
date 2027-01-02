// Implementation inspired by:
//   https://github.com/CedricGuillemet/ImHotKey

#include "ImGuiKeyboard.hh"

#include "ImGuiCpp.hh"
#include "ImGuiManager.hh"
#include "ImGuiUtils.hh"

#include "Keyboard.hh"
#include "KeyboardInfo.hh"
#include "MSXMotherBoard.hh"
#include "MsxKeyName.hh"
#include "UnicodeKeymap.hh"

#include "strCat.hh"
#include "utf8_unchecked.hh"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>

namespace openmsx {

using namespace std::literals;


namespace {

struct Key {
	const char* label; // for keys that don't type a character, see getLabel()
	gl::vec2 pos;
	gl::vec2 size;
	// The matrix position of the key, or its name: then it's only shown when
	// the MSX has it (e.g. the keypad keys), at its position on this MSX.
	std::variant<KeyMatrixPosition, MsxKeyName> matrixPosOrName;
};

}

// The keyboard of a standard international MSX (the positions of the keys on
// other MSX keyboards differ a bit, but the matrix positions are the same).
static constexpr std::array msxKeys = {
	Key{"F1",     {  0,  0}, {52,32}, KeyMatrixPosition{0x65}},
	Key{"F2",     { 56,  0}, {52,32}, KeyMatrixPosition{0x66}},
	Key{"F3",     {112,  0}, {52,32}, KeyMatrixPosition{0x67}},
	Key{"F4",     {168,  0}, {52,32}, KeyMatrixPosition{0x70}},
	Key{"F5",     {224,  0}, {52,32}, KeyMatrixPosition{0x71}},
	Key{"Select", {300,  0}, {52,32}, KeyMatrixPosition{0x76}},
	Key{"Stop",   {356,  0}, {52,32}, MsxKeyName::STOP}, // (on the Frael Bruc 100 not at 7,4)
	Key{"Home",   {432,  0}, {52,32}, KeyMatrixPosition{0x81}},
	Key{"Ins",    {488,  0}, {52,32}, KeyMatrixPosition{0x82}},
	Key{"Del",    {544,  0}, {52,32}, KeyMatrixPosition{0x83}},

	Key{"Esc",    {  0, 36}, {36,32}, KeyMatrixPosition{0x72}},
	Key{"1",      { 40, 36}, {36,32}, KeyMatrixPosition{0x01}},
	Key{"2",      { 80, 36}, {36,32}, KeyMatrixPosition{0x02}},
	Key{"3",      {120, 36}, {36,32}, KeyMatrixPosition{0x03}},
	Key{"4",      {160, 36}, {36,32}, KeyMatrixPosition{0x04}},
	Key{"5",      {200, 36}, {36,32}, KeyMatrixPosition{0x05}},
	Key{"6",      {240, 36}, {36,32}, KeyMatrixPosition{0x06}},
	Key{"7",      {280, 36}, {36,32}, KeyMatrixPosition{0x07}},
	Key{"8",      {320, 36}, {36,32}, KeyMatrixPosition{0x10}},
	Key{"9",      {360, 36}, {36,32}, KeyMatrixPosition{0x11}},
	Key{"0",      {400, 36}, {36,32}, KeyMatrixPosition{0x00}},
	Key{"-",      {440, 36}, {36,32}, KeyMatrixPosition{0x12}},
	Key{"=",      {480, 36}, {36,32}, KeyMatrixPosition{0x13}},
	Key{"\\",     {520, 36}, {36,32}, KeyMatrixPosition{0x14}},
	Key{"BS",     {560, 36}, {36,32}, KeyMatrixPosition{0x75}},

	Key{"Tab",    {  0, 72}, {56,32}, KeyMatrixPosition{0x73}},
	Key{"Q",      { 60, 72}, {36,32}, KeyMatrixPosition{0x46}},
	Key{"W",      {100, 72}, {36,32}, KeyMatrixPosition{0x54}},
	Key{"E",      {140, 72}, {36,32}, KeyMatrixPosition{0x32}},
	Key{"R",      {180, 72}, {36,32}, KeyMatrixPosition{0x47}},
	Key{"T",      {220, 72}, {36,32}, KeyMatrixPosition{0x51}},
	Key{"Y",      {260, 72}, {36,32}, KeyMatrixPosition{0x56}},
	Key{"U",      {300, 72}, {36,32}, KeyMatrixPosition{0x52}},
	Key{"I",      {340, 72}, {36,32}, KeyMatrixPosition{0x36}},
	Key{"O",      {380, 72}, {36,32}, KeyMatrixPosition{0x44}},
	Key{"P",      {420, 72}, {36,32}, KeyMatrixPosition{0x45}},
	Key{"[",      {460, 72}, {36,32}, KeyMatrixPosition{0x15}},
	Key{"]",      {500, 72}, {36,32}, KeyMatrixPosition{0x16}},
	Key{"Return", {548, 72}, {48,68}, KeyMatrixPosition{0x77}},

	Key{"Ctrl",   {  0,108}, {64,32}, KeyMatrixPosition{0x61}},
	Key{"A",      { 68,108}, {36,32}, KeyMatrixPosition{0x26}},
	Key{"S",      {108,108}, {36,32}, KeyMatrixPosition{0x50}},
	Key{"D",      {148,108}, {36,32}, KeyMatrixPosition{0x31}},
	Key{"F",      {188,108}, {36,32}, KeyMatrixPosition{0x33}},
	Key{"G",      {228,108}, {36,32}, KeyMatrixPosition{0x34}},
	Key{"H",      {268,108}, {36,32}, KeyMatrixPosition{0x35}},
	Key{"J",      {308,108}, {36,32}, KeyMatrixPosition{0x37}},
	Key{"K",      {348,108}, {36,32}, KeyMatrixPosition{0x40}},
	Key{"L",      {388,108}, {36,32}, KeyMatrixPosition{0x41}},
	Key{";",      {428,108}, {36,32}, KeyMatrixPosition{0x17}},
	Key{"'",      {468,108}, {36,32}, KeyMatrixPosition{0x20}},
	Key{"`",      {508,108}, {36,32}, KeyMatrixPosition{0x21}},

	Key{"Shift",  {  0,144}, {80,32}, KeyMatrixPosition{0x60}},
	Key{"Z",      { 84,144}, {36,32}, KeyMatrixPosition{0x57}},
	Key{"X",      {124,144}, {36,32}, KeyMatrixPosition{0x55}},
	Key{"C",      {164,144}, {36,32}, KeyMatrixPosition{0x30}},
	Key{"V",      {204,144}, {36,32}, KeyMatrixPosition{0x53}},
	Key{"B",      {244,144}, {36,32}, KeyMatrixPosition{0x27}},
	Key{"N",      {284,144}, {36,32}, KeyMatrixPosition{0x43}},
	Key{"M",      {324,144}, {36,32}, KeyMatrixPosition{0x42}},
	Key{",",      {364,144}, {36,32}, KeyMatrixPosition{0x22}},
	Key{".",      {404,144}, {36,32}, KeyMatrixPosition{0x23}},
	Key{"/",      {444,144}, {36,32}, KeyMatrixPosition{0x24}},
	Key{"Acc",    {484,144}, {36,32}, KeyMatrixPosition{0x25}},
	Key{"Shift",  {524,144}, {72,32}, KeyMatrixPosition{0x60}},

	Key{"Cap",    { 84,180}, {36,32}, KeyMatrixPosition{0x63}},
	Key{"Grp",    {124,180}, {36,32}, KeyMatrixPosition{0x62}},
	Key{"Space",  {164,180},{316,32}, KeyMatrixPosition{0x80}},
	Key{"Cod",    {484,180}, {36,32}, KeyMatrixPosition{0x64}},

	Key{"7",      {632,  0}, {36,32}, MsxKeyName::NUMPAD_7},
	Key{"8",      {672,  0}, {36,32}, MsxKeyName::NUMPAD_8},
	Key{"9",      {712,  0}, {36,32}, MsxKeyName::NUMPAD_9},
	Key{"-",      {752,  0}, {36,32}, MsxKeyName::NUMPAD_MINUS},
	Key{"4",      {632, 36}, {36,32}, MsxKeyName::NUMPAD_4},
	Key{"5",      {672, 36}, {36,32}, MsxKeyName::NUMPAD_5},
	Key{"6",      {712, 36}, {36,32}, MsxKeyName::NUMPAD_6},
	Key{"/",      {752, 36}, {36,32}, MsxKeyName::NUMPAD_SLASH},
	Key{"1",      {632, 72}, {36,32}, MsxKeyName::NUMPAD_1},
	Key{"2",      {672, 72}, {36,32}, MsxKeyName::NUMPAD_2},
	Key{"3",      {712, 72}, {36,32}, MsxKeyName::NUMPAD_3},
	Key{"*",      {752, 72}, {36,32}, MsxKeyName::NUMPAD_ASTERISK},
	Key{"0",      {632,108}, {36,32}, MsxKeyName::NUMPAD_0},
	Key{",",      {672,108}, {36,32}, MsxKeyName::NUMPAD_COMMA},
	Key{".",      {712,108}, {36,32}, MsxKeyName::NUMPAD_PERIOD},
	Key{"+",      {752,108}, {36,32}, MsxKeyName::NUMPAD_PLUS},

	// the video keys of some MSX computers without keypad (e.g. Pioneer PX-7)
	Key{"Computer",    {632,  0}, { 76,32}, MsxKeyName::COMPUTER},
	Key{"Video",       {712,  0}, { 76,32}, MsxKeyName::VIDEO},
	Key{"Superimpose", {632, 36}, {156,32}, MsxKeyName::SUPER_IMPOSE},

	Key{"←",      {652,144}, {36,68}, KeyMatrixPosition{0x84}},
	Key{"↑",      {692,144}, {36,32}, KeyMatrixPosition{0x85}},
	Key{"↓",      {692,180}, {36,32}, KeyMatrixPosition{0x86}},
	Key{"→",      {732,144}, {36,68}, KeyMatrixPosition{0x87}},
};

// The keyboard of the Spectravideo SVI-328
static constexpr std::array sviKeys = {
	Key{"F1",     {  0,  0}, {52,32}, KeyMatrixPosition{0x70}},
	Key{"F2",     { 56,  0}, {52,32}, KeyMatrixPosition{0x71}},
	Key{"F3",     {112,  0}, {52,32}, KeyMatrixPosition{0x72}},
	Key{"F4",     {168,  0}, {52,32}, KeyMatrixPosition{0x73}},
	Key{"F5",     {224,  0}, {52,32}, KeyMatrixPosition{0x74}},
	Key{"Stop",   {300,  0}, {52,32}, KeyMatrixPosition{0x65}},
	Key{"Cls",    {376,  0}, {36,32}, KeyMatrixPosition{0x75}},
	Key{"Ins",    {416,  0}, {36,32}, KeyMatrixPosition{0x76}},
	Key{"Del",    {456,  0}, {36,32}, KeyMatrixPosition{0x82}},

	Key{"Esc",    {  0, 36}, {36,32}, KeyMatrixPosition{0x64}},
	Key{"1",      { 40, 36}, {36,32}, KeyMatrixPosition{0x01}},
	Key{"2",      { 80, 36}, {36,32}, KeyMatrixPosition{0x02}},
	Key{"3",      {120, 36}, {36,32}, KeyMatrixPosition{0x03}},
	Key{"4",      {160, 36}, {36,32}, KeyMatrixPosition{0x04}},
	Key{"5",      {200, 36}, {36,32}, KeyMatrixPosition{0x05}},
	Key{"6",      {240, 36}, {36,32}, KeyMatrixPosition{0x06}},
	Key{"7",      {280, 36}, {36,32}, KeyMatrixPosition{0x07}},
	Key{"8",      {320, 36}, {36,32}, KeyMatrixPosition{0x10}},
	Key{"9",      {360, 36}, {36,32}, KeyMatrixPosition{0x11}},
	Key{"0",      {400, 36}, {36,32}, KeyMatrixPosition{0x00}},
	Key{"-",      {440, 36}, {36,32}, KeyMatrixPosition{0x20}},
	Key{"=",      {480, 36}, {36,32}, KeyMatrixPosition{0x15}},
	Key{"BS",     {520, 36}, {56,32}, KeyMatrixPosition{0x56}},

	Key{"Tab",    {  0, 72}, {56,32}, KeyMatrixPosition{0x81}},
	Key{"Q",      { 60, 72}, {36,32}, KeyMatrixPosition{0x41}},
	Key{"W",      {100, 72}, {36,32}, KeyMatrixPosition{0x47}},
	Key{"E",      {140, 72}, {36,32}, KeyMatrixPosition{0x25}},
	Key{"R",      {180, 72}, {36,32}, KeyMatrixPosition{0x42}},
	Key{"T",      {220, 72}, {36,32}, KeyMatrixPosition{0x44}},
	Key{"Y",      {260, 72}, {36,32}, KeyMatrixPosition{0x51}},
	Key{"U",      {300, 72}, {36,32}, KeyMatrixPosition{0x45}},
	Key{"I",      {340, 72}, {36,32}, KeyMatrixPosition{0x31}},
	Key{"O",      {380, 72}, {36,32}, KeyMatrixPosition{0x37}},
	Key{"P",      {420, 72}, {36,32}, KeyMatrixPosition{0x40}},
	Key{"[",      {460, 72}, {36,32}, KeyMatrixPosition{0x53}},
	Key{"]",      {500, 72}, {36,32}, KeyMatrixPosition{0x55}},
	Key{"\\",     {540, 72}, {36,32}, KeyMatrixPosition{0x54}},

	Key{"Caps",   {  0,108}, {36,68}, KeyMatrixPosition{0x83}},
	Key{"Ctrl",   { 40,108}, {56,32}, KeyMatrixPosition{0x61}},
	Key{"A",      {100,108}, {36,32}, KeyMatrixPosition{0x21}},
	Key{"S",      {140,108}, {36,32}, KeyMatrixPosition{0x43}},
	Key{"D",      {180,108}, {36,32}, KeyMatrixPosition{0x24}},
	Key{"F",      {220,108}, {36,32}, KeyMatrixPosition{0x26}},
	Key{"G",      {260,108}, {36,32}, KeyMatrixPosition{0x27}},
	Key{"H",      {300,108}, {36,32}, KeyMatrixPosition{0x30}},
	Key{"J",      {340,108}, {36,32}, KeyMatrixPosition{0x32}},
	Key{"K",      {380,108}, {36,32}, KeyMatrixPosition{0x33}},
	Key{"L",      {420,108}, {36,32}, KeyMatrixPosition{0x34}},
	Key{":",      {460,108}, {36,32}, KeyMatrixPosition{0x12}},
	Key{"'",      {500,108}, {36,32}, KeyMatrixPosition{0x13}},
	Key{"Enter",  {540,108}, {56,32}, KeyMatrixPosition{0x66}},

	Key{"Shift",  { 40,144}, {76,32}, KeyMatrixPosition{0x60}},
	Key{"Z",      {120,144}, {36,32}, KeyMatrixPosition{0x52}},
	Key{"X",      {160,144}, {36,32}, KeyMatrixPosition{0x50}},
	Key{"C",      {200,144}, {36,32}, KeyMatrixPosition{0x23}},
	Key{"V",      {240,144}, {36,32}, KeyMatrixPosition{0x46}},
	Key{"B",      {280,144}, {36,32}, KeyMatrixPosition{0x22}},
	Key{"N",      {320,144}, {36,32}, KeyMatrixPosition{0x36}},
	Key{"M",      {360,144}, {36,32}, KeyMatrixPosition{0x35}},
	Key{",",      {400,144}, {36,32}, KeyMatrixPosition{0x14}},
	Key{".",      {440,144}, {36,32}, KeyMatrixPosition{0x16}},
	Key{"/",      {480,144}, {36,32}, KeyMatrixPosition{0x17}},
	Key{"Shift",  {520,144}, {76,32}, KeyMatrixPosition{0x60}},

	Key{"LGrp",   { 80,180}, {36,32}, KeyMatrixPosition{0x62}},
	Key{"RGrp",   {120,180}, {36,32}, KeyMatrixPosition{0x63}},
	Key{"Space",  {160,180},{316,32}, KeyMatrixPosition{0x80}},

	Key{"Sel",    {620,  0}, {36,32}, KeyMatrixPosition{0x84}},
	Key{"↑",      {660,  0}, {36,32}, KeyMatrixPosition{0x57}},
	Key{"Print",  {700,  0}, {36,32}, KeyMatrixPosition{0x85}},
	Key{"/",      {740,  0}, {36,32}, MsxKeyName::NUMPAD_SLASH},
	Key{"←",      {620, 36}, {36,32}, KeyMatrixPosition{0x67}},
	Key{"↓",      {660, 36}, {36,32}, KeyMatrixPosition{0x77}},
	Key{"→",      {700, 36}, {36,32}, KeyMatrixPosition{0x87}},
	Key{"*",      {740, 36}, {36,32}, MsxKeyName::NUMPAD_ASTERISK},
	Key{"7",      {620, 72}, {36,32}, MsxKeyName::NUMPAD_7},
	Key{"8",      {660, 72}, {36,32}, MsxKeyName::NUMPAD_8},
	Key{"9",      {700, 72}, {36,32}, MsxKeyName::NUMPAD_9},
	Key{"+",      {740, 72}, {36,32}, MsxKeyName::NUMPAD_PLUS},
	Key{"4",      {620,108}, {36,32}, MsxKeyName::NUMPAD_4},
	Key{"5",      {660,108}, {36,32}, MsxKeyName::NUMPAD_5},
	Key{"6",      {700,108}, {36,32}, MsxKeyName::NUMPAD_6},
	Key{"-",      {740,108}, {36,32}, MsxKeyName::NUMPAD_MINUS},
	Key{"1",      {620,144}, {36,32}, MsxKeyName::NUMPAD_1},
	Key{"2",      {660,144}, {36,32}, MsxKeyName::NUMPAD_2},
	Key{"3",      {700,144}, {36,32}, MsxKeyName::NUMPAD_3},
	Key{"Enter",  {740,144}, {36,68}, MsxKeyName::NUMPAD_ENTER}, // wired to the main Enter key
	Key{"0",      {620,180}, {36,32}, MsxKeyName::NUMPAD_0},
	Key{",",      {660,180}, {36,32}, MsxKeyName::NUMPAD_COMMA},
	Key{".",      {700,180}, {36,32}, MsxKeyName::NUMPAD_PERIOD},
};

// The keyboard of the Sega SC-3000 (and the SK-1100)
static constexpr std::array segaKeys = {
	Key{"1",      { 40,  0}, {36,32}, KeyMatrixPosition{0x00}},
	Key{"2",      { 80,  0}, {36,32}, KeyMatrixPosition{0x10}},
	Key{"3",      {120,  0}, {36,32}, KeyMatrixPosition{0x20}},
	Key{"4",      {160,  0}, {36,32}, KeyMatrixPosition{0x30}},
	Key{"5",      {200,  0}, {36,32}, KeyMatrixPosition{0x40}},
	Key{"6",      {240,  0}, {36,32}, KeyMatrixPosition{0x50}},
	Key{"7",      {280,  0}, {36,32}, KeyMatrixPosition{0x60}},
	Key{"8",      {320,  0}, {36,32}, KeyMatrixPosition{0x70}},
	Key{"9",      {360,  0}, {36,32}, KeyMatrixPosition{0x80}},
	Key{"0",      {400,  0}, {36,32}, KeyMatrixPosition{0x90}},
	Key{"-",      {440,  0}, {36,32}, KeyMatrixPosition{0xA0}},
	Key{"^",      {480,  0}, {36,32}, KeyMatrixPosition{0xB0}},
	Key{"\\",     {520,  0}, {36,32}, KeyMatrixPosition{0xC0}},
	Key{"Break",  {580,  0}, {52,32}, KeyMatrixPosition{0xD0}},

	Key{"Func",   {  0, 36}, {56,32}, KeyMatrixPosition{0xC3}},
	Key{"Q",      { 60, 36}, {36,32}, KeyMatrixPosition{0x01}},
	Key{"W",      {100, 36}, {36,32}, KeyMatrixPosition{0x11}},
	Key{"E",      {140, 36}, {36,32}, KeyMatrixPosition{0x21}},
	Key{"R",      {180, 36}, {36,32}, KeyMatrixPosition{0x31}},
	Key{"T",      {220, 36}, {36,32}, KeyMatrixPosition{0x41}},
	Key{"Y",      {260, 36}, {36,32}, KeyMatrixPosition{0x51}},
	Key{"U",      {300, 36}, {36,32}, KeyMatrixPosition{0x61}},
	Key{"I",      {340, 36}, {36,32}, KeyMatrixPosition{0x07}},
	Key{"O",      {380, 36}, {36,32}, KeyMatrixPosition{0x17}},
	Key{"P",      {420, 36}, {36,32}, KeyMatrixPosition{0x27}},
	Key{"@",      {460, 36}, {36,32}, KeyMatrixPosition{0x37}},
	Key{"[",      {500, 36}, {36,32}, KeyMatrixPosition{0x47}},
	Key{"CR",     {548, 36}, {48,68}, KeyMatrixPosition{0x56}},

	Key{"Ctrl",   {  0, 72}, {64,32}, KeyMatrixPosition{0xD2}},
	Key{"A",      { 68, 72}, {36,32}, KeyMatrixPosition{0x02}},
	Key{"S",      {108, 72}, {36,32}, KeyMatrixPosition{0x12}},
	Key{"D",      {148, 72}, {36,32}, KeyMatrixPosition{0x22}},
	Key{"F",      {188, 72}, {36,32}, KeyMatrixPosition{0x32}},
	Key{"G",      {228, 72}, {36,32}, KeyMatrixPosition{0x42}},
	Key{"H",      {268, 72}, {36,32}, KeyMatrixPosition{0x52}},
	Key{"J",      {308, 72}, {36,32}, KeyMatrixPosition{0x62}},
	Key{"K",      {348, 72}, {36,32}, KeyMatrixPosition{0x06}},
	Key{"L",      {388, 72}, {36,32}, KeyMatrixPosition{0x16}},
	Key{";",      {428, 72}, {36,32}, KeyMatrixPosition{0x26}},
	Key{":",      {468, 72}, {36,32}, KeyMatrixPosition{0x36}},
	Key{"]",      {508, 72}, {36,32}, KeyMatrixPosition{0x46}},

	Key{"Shift",  {  0,108}, {80,32}, KeyMatrixPosition{0xD3}},
	Key{"Z",      { 84,108}, {36,32}, KeyMatrixPosition{0x03}},
	Key{"X",      {124,108}, {36,32}, KeyMatrixPosition{0x13}},
	Key{"C",      {164,108}, {36,32}, KeyMatrixPosition{0x23}},
	Key{"V",      {204,108}, {36,32}, KeyMatrixPosition{0x33}},
	Key{"B",      {244,108}, {36,32}, KeyMatrixPosition{0x43}},
	Key{"N",      {284,108}, {36,32}, KeyMatrixPosition{0x53}},
	Key{"M",      {324,108}, {36,32}, KeyMatrixPosition{0x63}},
	Key{",",      {364,108}, {36,32}, KeyMatrixPosition{0x05}},
	Key{".",      {404,108}, {36,32}, KeyMatrixPosition{0x15}},
	Key{"/",      {444,108}, {36,32}, KeyMatrixPosition{0x25}},
	Key{"Pi",     {484,108}, {36,32}, KeyMatrixPosition{0x35}},
	Key{"Shift",  {524,108}, {72,32}, KeyMatrixPosition{0xD3}},

	Key{"Graph",  { 84,144}, {48,32}, KeyMatrixPosition{0xD1}},
	Key{"Eng/Kana",{136,144}, {56,32}, KeyMatrixPosition{0x04}},
	Key{"Space",  {196,144},{248,32}, KeyMatrixPosition{0x14}},
	Key{"Home",   {452,144}, {48,32}, KeyMatrixPosition{0x24}},
	Key{"Ins",    {504,144}, {48,32}, KeyMatrixPosition{0x34}},

	Key{"↑",      {640, 36}, {36,32}, KeyMatrixPosition{0x66}},
	Key{"←",      {600, 72}, {36,32}, KeyMatrixPosition{0x55}},
	Key{"→",      {680, 72}, {36,32}, KeyMatrixPosition{0x65}},
	Key{"↓",      {640,108}, {36,32}, KeyMatrixPosition{0x45}},
};

static std::optional<unsigned> getPrintable(const KeyboardInfo& info, KeyMatrixPosition pos, uint8_t mods)
{
	auto u = info.getUnicode(pos, mods);
	if (u && (*u > 0x20) && (*u != 0x7f) && (*u != 0xa0)) return u;
	return {};
}

// Which character does a key type while these modifiers are active? Returns
// nullopt if it types nothing (visible).
//
// This uses the unicodemap in reverse. The unicodemap tells for each character
// how to type it: one key with one combination of modifiers. So when a
// combination is NOT in the unicodemap, there are two possibilities:
//  - it types nothing, or
//  - it types a character that's already listed with another combination.
// The unicodemap doesn't tell which of the two it is. The rules below find the
// second case: they describe which modifiers make no difference on the MSX.
// (Known exception: the backslash key on international machines types nothing
// with CODE, but rule 1 says it still types a backslash.)
static std::optional<unsigned> getTypedCharacter(
	std::span<const Key> keys, const KeyboardInfo& info, KeyMatrixPosition pos, uint8_t mods)
{
	using Mask = UnicodeKeymap::KeyInfo;
	static constexpr uint8_t SHIFT_GRAPH = Mask::SHIFT_MASK | Mask::GRAPH_MASK;

	// Rule 1: CODE/KANA makes no difference for keys that have no character
	// with it at all. E.g. digits on Russian and Korean machines.
	if (!(info.getUnicodeKeymap().getRelevantMods({pos, 0}) & Mask::CODE_MASK)) {
		mods &= ~Mask::CODE_MASK;
	}
	// Rule 2: CODE/KANA makes no difference together with GRAPH.
	if (mods & Mask::GRAPH_MASK) {
		mods &= ~Mask::CODE_MASK;
	}
	// Rule 3: SHIFT makes no difference together with GRAPH on machines that
	// have no characters for SHIFT+GRAPH at all. E.g. Japanese machines.
	if (((mods & SHIFT_GRAPH) == SHIFT_GRAPH) &&
	    std::ranges::none_of(keys, [&](const auto& key) {
	            const auto* keyPos = std::get_if<KeyMatrixPosition>(&key.matrixPosOrName);
	            return keyPos && getPrintable(info, *keyPos, SHIFT_GRAPH).has_value();
	    })) {
		mods &= ~Mask::SHIFT_MASK;
	}

	// Rule 4: CAPS only makes a difference for the characters that are in the
	// unicodemap both with and without it (kana), and for letters (see below).
	auto find = [&](uint8_t modMask) {
		auto u = getPrintable(info, pos, modMask);
		return u ? u : getPrintable(info, pos, modMask ^ Mask::CAPS_MASK);
	};
	auto result = find(mods);

	// Rule 5: SHIFT makes no difference for kana, except for the few keys that
	// do have another character with SHIFT (those were found above).
	if (!result && (mods & Mask::SHIFT_MASK)) {
		auto kana = find(mods & ~Mask::SHIFT_MASK);
		if (kana && (0x3040 <= *kana) && (*kana <= 0x30ff)) result = kana;
	}

	// The unicodemap has the letters without CAPS: that swaps upper and lower case.
	if (result && (mods & Mask::CAPS_MASK)) {
		bool letter = (('a' <= *result) && (*result <= 'z')) ||
		              (('A' <= *result) && (*result <= 'Z'));
		if (letter) *result ^= 0x20;
	}
	return result;
}

// The label of a key: for keys that type a character, what they type on this
// machine (without and with SHIFT), according to the unicodemap (and the
// character set) of the machine. That's also what the 'type' command and the
// CHARACTER mapping mode use. While modifiers are active ('mods'): only what
// the key types with those, empty if that's nothing. Other keys keep the label
// of the table, and so do the keys with a name (e.g. a keypad key that is
// wired to a key of the main keyboard keeps the label of its key cap).
static std::string getLabel(std::span<const Key> keys, const Key& key,
                            const KeyboardInfo& info, uint8_t mods)
{
	using Mask = UnicodeKeymap::KeyInfo;
	const auto* keyPos = std::get_if<KeyMatrixPosition>(&key.matrixPosOrName);
	if (!keyPos) return key.label;
	const auto& pos = *keyPos;
	auto base  = getPrintable(info, pos, 0);
	auto shift = getPrintable(info, pos, Mask::SHIFT_MASK);
	auto toUtf8 = [](unsigned u) {
		std::string result;
		utf8::unchecked::append(u, std::back_inserter(result));
		return result;
	};
	if (mods) {
		if (auto u = getTypedCharacter(keys, info, pos, mods)) return toUtf8(*u);
	}
	if (info.isDeadKey(pos)) return "Dead";
	if (!base && !shift) return key.label;
	if (mods) return {}; // types nothing with these modifiers
	if (!base) return toUtf8(*shift);
	if (!shift || (*shift == *base)) return toUtf8(*base);
	// a letter with its capital (or the other way around): only the capital
	if (('a' <= *base) && (*base <= 'z') && (*shift == *base - 32)) return toUtf8(*shift);
	if (('A' <= *base) && (*base <= 'Z') && (*shift == *base + 32)) return toUtf8(*base);
	// like on the keycaps: the shifted character above the other one
	return strCat(toUtf8(*shift), '\n', toUtf8(*base));
}

// Does the current font have all characters of this label?
static bool inFont(std::string_view label)
{
	auto* font = ImGui::GetFont();
	for (auto it = label.begin(); it != label.end(); /**/) {
		auto u = utf8::unchecked::next(it);
		if ((u > IM_UNICODE_CODEPOINT_MAX) || !font->IsGlyphInFont(ImWchar(u))) return false;
	}
	return true;
}

void ImGuiKeyboard::save(ImGuiTextBuffer& buf)
{
	savePersistent(buf, *this, persistentElements);
}

void ImGuiKeyboard::loadLine(std::string_view name, zstring_view value)
{
	loadOnePersistent(name, value, *this, persistentElements);
}

void ImGuiKeyboard::paint(MSXMotherBoard* motherBoard)
{
	if (!show) return;

	if (!motherBoard) return;
	const auto* keyboard = motherBoard->getKeyboard();
	if (!keyboard) return;
	auto matrix = keyboard->getKeys();

	std::span<const Key> keys;
	switch (keyboard->getMatrix()) {
		using enum Keyboard::Matrix;
		case MSX:  keys = msxKeys;  break;
		case SVI:  keys = sviKeys;  break;
		case SEGA: keys = segaKeys; break;
		default:   break; // e.g. ColecoVision: no keyboard
	}

	using KeyInfo = UnicodeKeymap::KeyInfo;
	auto mods = keyboard->getActiveModifiers();
	// The normal labels show both the character without and with SHIFT, and
	// only the capital of letters: also use those for only CAPS, and for
	// CTRL (that doesn't type visible characters).
	if ((mods & KeyInfo::CTRL_MASK) ||
	    !(mods & (KeyInfo::SHIFT_MASK | KeyInfo::GRAPH_MASK | KeyInfo::CODE_MASK))) {
		mods = 0;
	}
	bool otherMachine = motherBoard->getMachineID() != labelsMachineID;
	auto calcLabels = [&](std::vector<std::string>& result, uint8_t modMask) {
		result.clear();
		for (const auto& key : keys) {
			result.push_back(getLabel(keys, key, keyboard->getKeyboardInfo(), modMask));
		}
	};
	if (otherMachine) calcLabels(labels, 0);
	if (otherMachine || (mods != labelsModifiers)) calcLabels(modLabels, mods);
	labelsMachineID = motherBoard->getMachineID();
	labelsModifiers = mods;
	// the matrix position of a key on this machine (invalid: not shown)
	auto position = [&](const Key& key) {
		if (const auto* name = std::get_if<MsxKeyName>(&key.matrixPosOrName)) {
			return keyboard->getKeyboardInfo().getMsxKeyPosition(*name);
		}
		return std::get<KeyMatrixPosition>(key.matrixPosOrName);
	};

	ImGui::SetNextWindowSize({640, 200}, ImGuiCond_FirstUseEver);
	im::Window("Virtual keyboard", &show, [&]{
		if (keys.empty()) {
			ImGui::TextUnformatted("This machine has no keyboard."sv);
			return;
		}

		// (also the keys that are not shown: then switching between
		// machines with and without keypad doesn't change the key size)
		gl::vec2 maxXY;
		for (const auto& key : keys) {
			maxXY = max(maxXY, key.pos + key.size);
		}
		gl::vec2 available = ImGui::GetContentRegionAvail();
		float scale = min_component(available / maxXY);

		gl::vec2 origin = ImGui::GetCursorPos();
		im::ID_for_range(keys.size(), [&](int i) {
			const auto& key = keys[i];
			auto pos = position(key);
			if (!pos.isValid()) return;
			auto row    = pos.getRow();
			auto column = pos.getColumn();
			auto mask = 1 << column;
			bool active = !(matrix[row] & mask);

			ImGui::SetCursorPos(origin + scale * key.pos);
			im::StyleColor(ImGuiCol_Button, getColor(active ? imColor::KEY_ACTIVE : imColor::KEY_NOT_ACTIVE), [&]{
				ImGui::Button("##key", scale * key.size);
			});
			// Center the label, but if it's too high show the bottom part: that's
			// what the key types without SHIFT. (Button() would show the top.)
			// When the font doesn't have the character (e.g. it may not have
			// Japanese characters): show the normal label, but dimmed. (A key
			// that types nothing is empty.)
			bool dim = mods && !inFont(modLabels[i]);
			const char* label = ((mods && !dim) ? modLabels : labels)[i].c_str();
			gl::vec2 tl = ImGui::GetItemRectMin();
			gl::vec2 br = ImGui::GetItemRectMax();
			auto space = br - tl - gl::vec2(ImGui::CalcTextSize(label));
			gl::vec2 offset(std::max(0.5f * space.x, 0.0f), std::min(0.5f * space.y, space.y));
			ImVec4 clip(tl.x, tl.y, br.x, br.y);
			ImGui::GetWindowDrawList()->AddText(nullptr, 0.0f, tl + offset,
				ImGui::GetColorU32(dim ? ImGuiCol_TextDisabled : ImGuiCol_Text),
				label, nullptr, 0.0f, &clip);

			if (ImGui::IsItemActivated()) {
				manager.execute(makeTclList("keymatrixdown", row, mask));
			}
			if (ImGui::IsItemDeactivated()) {
				manager.execute(makeTclList("keymatrixup", row, mask));
			}
			if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
				manager.execute(makeTclList((active ? "keymatrixup"sv : "keymatrixdown"sv),
							row, mask));
			}
		});
	});
}

} // namespace openmsx
