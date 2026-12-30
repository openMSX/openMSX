#ifndef KEYBOARDINFO_HH
#define KEYBOARDINFO_HH

#include "KeyMatrixPosition.hh"
#include "MsxChar2Unicode.hh"
#include "MsxKeyName.hh"
#include "UnicodeKeymap.hh"

#include "stl.hh"

#include <array>
#include <cassert>
#include <span>
#include <string_view>
#include <optional>
#include <vector>

namespace openmsx {

class KeyboardInfo {
public:
	explicit KeyboardInfo(std::string_view keyboardType);

	/** The position of the key, or an invalid position if this keyboard
	  * doesn't have it. */
	[[nodiscard]] KeyMatrixPosition getMsxKeyPosition(MsxKeyName keyName) const {
		return keyPositions[keyName];
	}
	/** The keys of this keyboard. */
	[[nodiscard]] std::vector<MsxKeyName> getMsxKeyNames() const;
	/** The keys at 'pos', in the order of the keyboard_info file: usually
	  * one or none, more when keys are wired to the same position. */
	[[nodiscard]] std::span<const MsxKeyName> getMsxKeyNames(KeyMatrixPosition pos) const;

	[[nodiscard]] const UnicodeKeymap& getUnicodeKeymap() const {
		assert(unicodeKeymap);
		return *unicodeKeymap;
	}

	[[nodiscard]] const MsxChar2Unicode& getMsxChars() const {
		assert(msxChars);
		return *msxChars;
	}

	/** The character that the key at 'pos' types with exactly the
	  * modifiers in 'modMask', see UnicodeKeymap::getUnicode() (with the
	  * character set of this keyboard).
	  */
	[[nodiscard]] std::optional<unsigned> getUnicode(KeyMatrixPosition pos, uint8_t modMask) const {
		return getUnicodeKeymap().getUnicode(pos, modMask, getMsxChars());
	}
	/** Is the key at 'pos' one of the dead keys? */
	[[nodiscard]] bool isDeadKey(KeyMatrixPosition pos) const {
		return getUnicodeKeymap().isDeadKey(pos);
	}

private:
	void parseKeyboardInfoFile(std::string_view file);

private:
	array_with_enum_index<MsxKeyName, KeyMatrixPosition> keyPositions; // invalid if not on this keyboard
	// per matrix position (getRowCol()): the names of its cell
	std::array<std::vector<MsxKeyName>, KeyMatrixPosition::NUM_ROWCOL> keyNamesAt;

	std::optional<UnicodeKeymap> unicodeKeymap; // optional because of delayed initialization
	std::optional<MsxChar2Unicode> msxChars; // optional because of delayed initialization
};

} // namespace openmsx

#endif
