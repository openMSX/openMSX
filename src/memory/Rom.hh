// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef ROM_HH
#define ROM_HH

#include "MappedFile.hh"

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
class RomDebuggable;
class TclObject;

class Rom final
{
public:
	/** Check on the size of a ROM image.
	  * Usage:
	  *   Rom::SizeCheck().is(0x4000)              exactly 16kB
	  *   Rom::SizeCheck().oneOf(0x4000, 0x8000)   16kB or 32kB
	  *   Rom::SizeCheck().multipleOf(0x4000).max(0x400000)
	  * The steps can be chained in any order. They are checked in that
	  * order and the first one that fails is reported.
	  * A default constructed object accepts any size.
	  */
	class SizeCheck
	{
	public:
		// Must throw an MSXException when 'size' is not acceptable.
		// 'name' is the name of the ROM, for the error message.
		using Check = std::function<void(size_t size, std::string_view name)>;

		SizeCheck() = default;
		explicit SizeCheck(Check check_) : check(std::move(check_)) {}

		[[nodiscard]] SizeCheck is(size_t size) const;
		template<std::convertible_to<size_t>... Sizes>
		[[nodiscard]] SizeCheck oneOf(Sizes... sizes) const {
			return then(std::array{size_t(sizes)...},
				[](size_t size, const auto& list) { return std::ranges::contains(list, size); },
				[](const auto& list) { return formatList(list); });
		}
		[[nodiscard]] SizeCheck multipleOf(size_t size) const; // not zero
		[[nodiscard]] SizeCheck powerOfTwo() const;
		[[nodiscard]] SizeCheck min(size_t size) const;
		[[nodiscard]] SizeCheck max(size_t size) const;

		void operator()(size_t size, std::string_view romName) const {
			if (check) check(size, romName);
		}

	private:
		// Extend the chain with one step:
		//  - Test{}(size, value) returns whether 'size' is ok.
		//  - Expected{}(value) returns a description of what is
		//    accepted. It's only called when the test failed.
		// Both must be stateless. So (only) 'value' is stored.
		template<typename Value, typename Test, typename Expected>
		[[nodiscard]] SizeCheck then(Value value, Test, Expected) const {
			auto step = [value](size_t size, std::string_view name) {
				if (!Test{}(size, value)) {
					throwError(size, name, Expected{}(value));
				}
			};
			if (!check) return SizeCheck(step);
			return SizeCheck([prev = check, step](size_t size, std::string_view name) {
				prev(size, name);
				step(size, name);
			});
		}
		[[noreturn]] static void throwError(
			size_t size, std::string_view name, std::string_view expected);
		[[nodiscard]] static std::string formatList(std::span<const size_t> sizes);

	private:
		Check check;
	};

public:
	Rom(std::string name_, static_string_view description_,
	    DeviceConfig& config, SizeCheck sizeCheck)
		: Rom(std::move(name_), description_, config, {}, std::move(sizeCheck)) {}
	Rom(std::string name, static_string_view description,
	    DeviceConfig& config, std::string_view id = {}, SizeCheck sizeCheck = {});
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

	/** Check the size of an already loaded rom, throws when it's wrong. */
	void check(const SizeCheck& sizeCheck) const { sizeCheck(size(), name); }

	/**
	 * Add dict values with info to result
	 */
	void getInfo(TclObject& result) const;

private:
	void init(MSXMotherBoard& motherBoard, XMLElement& config,
	          const FileContext& context, const SizeCheck& sizeCheck);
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

} // namespace openmsx

#endif
