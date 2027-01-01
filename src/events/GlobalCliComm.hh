// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef GLOBALCLICOMM_HH
#define GLOBALCLICOMM_HH

#include "CliComm.hh"

#include "hash_map.hh"
#include "hash_set.hh"
#include "stl.hh"
#include "xxhash.hh"

#include <array>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace openmsx {

class CliListener;

class GlobalCliComm final : public CliComm
{
public:
	GlobalCliComm() = default;
	GlobalCliComm(const GlobalCliComm&) = delete;
	GlobalCliComm(GlobalCliComm&&) = delete;
	GlobalCliComm& operator=(const GlobalCliComm&) = delete;
	GlobalCliComm& operator=(GlobalCliComm&&) = delete;
	~GlobalCliComm();

	CliListener* addListener(std::unique_ptr<CliListener> listener);
	std::unique_ptr<CliListener> removeListener(CliListener& listener);

	// Before this method has been called commands send over external
	// connections are not yet processed (but they keep pending).
	void setAllowExternalCommands();

	/** While at least one object of this class exists, GlobalCliComm adds
	  * a note to warnings that they won't be shown again in such a scope,
	  * and drops the ones that it already passed on with that note earlier
	  * in this session.
	  */
	class LoadingScope {
	public:
		explicit LoadingScope(GlobalCliComm& cliComm_);
		LoadingScope(const LoadingScope&) = delete;
		LoadingScope(LoadingScope&&) = delete;
		LoadingScope& operator=(const LoadingScope&) = delete;
		LoadingScope& operator=(LoadingScope&&) = delete;
		~LoadingScope();
	private:
		GlobalCliComm& cliComm;
	};

	// CliComm
	void log(LogLevel level, std::string_view message, float fraction) override;
	void update(UpdateType type, std::string_view name,
	            std::string_view value) override;
	void updateFiltered(UpdateType type, std::string_view name,
	            std::string_view value) override;

private:
	void updateHelper(UpdateType type, std::string_view machine,
	                  std::string_view name, std::string_view value);

private:
	array_with_enum_index<CliComm::UpdateType, hash_map<std::string, std::string, XXHasher>> prevValues;

	// The texts of the warnings that were passed on in a LoadingScope (with
	// the note that they won't be shown again in such a scope).
	hash_set<std::string, std::identity, XXHasher> shownWarnings;
	// The number of LoadingScope objects that exist.
	int loadingScopes = 0;

	std::vector<std::unique_ptr<CliListener>> listeners; // unordered
	std::mutex mutex; // lock access to listeners member
	bool delivering = false;
	bool allowExternalCommands = false;

	friend class MSXCliComm;
};

} // namespace openmsx

#endif
