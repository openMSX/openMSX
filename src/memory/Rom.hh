#ifndef ROM_HH
#define ROM_HH

#include "MappedFile.hh"
#include "MSXException.hh"

#include "MemBuffer.hh"
#include "sha1.hh"
#include "static_string_view.hh"

#include <algorithm>
#include <array>
#include <cassert>
#include <concepts>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace openmsx {

class MSXMotherBoard;
class XMLElement;
class DeviceConfig;
class FileContext;
class Rom;
class RomDebuggable;
class TclObject;

class RequiredSize
{
public:
	using Check = std::function<void(Rom&)>;

	RequiredSize() = default;

	explicit RequiredSize(Check validator)
	        : check(std::move(validator))
	{
	}

	// RequiredSize(0x4000) or RequiredSize(0x4000, 0x8000)
	template<std::integral... Sizes>
		requires(sizeof...(Sizes) >= 1)
	explicit RequiredSize(Sizes... sizes);

	// RequiredSize::NonZeroMultipleOf(0x2000)
	static RequiredSize NonZeroMultipleOf(size_t multiple);

	// RequiredSize::PowerOfTwo()
	static RequiredSize PowerOfTwo();

	// RequiredSize::AtLeast(0x4000)
	static RequiredSize AtLeast(size_t minimum);

	void operator()(Rom& rom) const
	{
		if (check) check(rom);
	}

private:
	static std::string formatHexArray(std::span<const size_t> values);

	Check check;
};

class Rom final
{
public:
	Rom(std::string name_, static_string_view description_,
	    DeviceConfig& config, RequiredSize check)
		: Rom(std::move(name_), description_, config, {}, std::move(check)) {}
	Rom(std::string name_, static_string_view description_,
	    DeviceConfig& config, std::string_view id = {})
		: Rom(std::move(name_), description_, config, id, RequiredSize{}) {}
	Rom(std::string name_, static_string_view description_,
	    DeviceConfig& config, std::string_view id, RequiredSize check);
	Rom(Rom&& other) noexcept;
	~Rom();

	[[nodiscard]] const uint8_t& operator[](size_t address) const {
		assert(address < rom.size());
		return rom[address];
	}
	[[nodiscard]] auto size()  const { return rom.size(); }
	[[nodiscard]] auto begin() const { return rom.begin(); }
	[[nodiscard]] auto end()   const { return rom.end(); }

	[[nodiscard]] const std::string& getFilename() const { return filename; }
	[[nodiscard]] const std::string& getName() const { return name; }
	[[nodiscard]] std::string_view getDescription() const { return description; }
	[[nodiscard]] const Sha1Sum& getOriginalSHA1() const;
	[[nodiscard]] const Sha1Sum& getSHA1() const;

	void addPadding(size_t newSize, uint8_t filler = 0xff);

	/**
	 * Add dict values with info to result
	 */
	void getInfo(TclObject& result) const;

private:
	void init(MSXMotherBoard& motherBoard, XMLElement& config,
	          const FileContext& context);
	[[nodiscard]] bool checkSHA1(const XMLElement& config) const;

private:
	// !! update the move constructor when changing these members !!
	std::span<const uint8_t> rom;
	MemBuffer<uint8_t> extendedRom;

	std::string filename;
	std::optional<MappedFile<uint8_t>> mmap; // non-const to allow patching

	mutable Sha1Sum originalSha1;
	mutable Sha1Sum actualSha1;
	std::string name;
	/*const*/ static_string_view description; // not const to allow move

	// This must come after 'name':
	//   the destructor of RomDebuggable calls Rom::getName(), which still
	//   needs the Rom::name member.
	std::unique_ptr<RomDebuggable> romDebuggable; // can be nullptr
};

template<std::integral... Sizes>
	requires(sizeof...(Sizes) >= 1)
RequiredSize::RequiredSize(Sizes... sizes)
{
	constexpr std::size_t N = sizeof...(Sizes);
	const std::array<std::size_t, N> expected{static_cast<size_t>(sizes)...};
	assert(std::ranges::is_sorted(expected));

	if constexpr (N == 1) {
		check = [expected](Rom& rom) {
			const size_t actual = rom.size();
			if (actual != expected[0]) {
				throw MSXException("Invalid ROM size for ", rom.getName(),
							": got 0x", hex_string(actual),
							", expected 0x", hex_string(expected[0]));
			}
		};
	} else {
		check = [expected](Rom& rom) {
			const size_t actual = rom.size();
			if (!std::ranges::contains(expected, actual)) {
				throw MSXException("Invalid ROM size for ", rom.getName(),
							": got 0x", hex_string(actual),
							", expected one of [", formatHexArray(expected), ']');
			}
		};
	}
}

} // namespace openmsx

#endif
