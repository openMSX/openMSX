#ifndef RETROACHIEVEMENTS_HH
#define RETROACHIEVEMENTS_HH

#include "EmuTime.hh"
#include "EventListener.hh"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct rc_runtime_t;
struct rc_runtime_event_t;

namespace openmsx {

class AchievementsCmd;
class Debuggable;
class MSXMotherBoard;
class VDP;

/** Detects RetroAchievements (https://retroachievements.org) locally.
  *
  * An achievement set (the JSON as the RetroAchievements server sends it for
  * a game) is loaded with the 'achievements' command. Its conditions are
  * evaluated by the rcheevos runtime once per VDP frame, on the end of frame
  * event (as 'after frame' in Tcl). Nothing is sent to the server.
  *
  * With 'achievements autoload' the set is chosen automatically, now and at
  * each boot: the one for the MD5 of the inserted game (cartridge, disk or
  * cassette), from share/achievements/<md5>.json.
  *
  * Unlocked achievements are kept per game in
  * persistent/achievements/<game id>.txt (one line per achievement: id, date
  * and title); those are not evaluated again.
  *
  * Achievement addresses refer to the raw main RAM of the MSX2+ of blueMSX,
  * on which the sets are made: the memory mapper segments one after the
  * other (segment N at N * 16kB). Plain RAM (without a mapper) is read as a
  * mapper in the state the BIOS leaves it in: segment 0 in page 3, segment 1
  * in page 2, and so on.
  */
class RetroAchievements final : private EventListener
{
public:
	struct Achievement {
		uint32_t id;
		uint32_t points;
		std::string title;
		std::string description;
		bool unlocked = false;
		std::string unlockDate; // only when unlocked (may be unknown)
	};

	struct Progress {
		unsigned value;
		unsigned target;
		std::string text; // e.g. "37000/50000" or "74%"
	};

	explicit RetroAchievements(MSXMotherBoard& motherBoard);
	~RetroAchievements();

	RetroAchievements(const RetroAchievements&) = delete;
	RetroAchievements& operator=(const RetroAchievements&) = delete;

	/** Loads an achievement set (JSON), replacing the current one, and
	  * stops autoload.
	  * @return Message describing what was loaded. */
	std::string load(const std::string& filename);

	/** Loads the set for the inserted game, now and at each boot.
	  * @return Message describing what was (not) found. */
	std::string autoload();

	/** Unloads the set and stops autoload. */
	void unload();

	[[nodiscard]] bool isAutoload() const { return autoloadActive; }
	/** What the last autoload found (or why it found nothing). */
	[[nodiscard]] const std::string& getAutoloadResult() const { return autoloadResult; }

	[[nodiscard]] bool isActive() const { return runtime != nullptr; }
	[[nodiscard]] const std::string& getTitle() const { return title; }
	[[nodiscard]] const std::vector<Achievement>& getAchievements() const { return achievements; }

	/** Progress towards a (locked) achievement, if the set measures it. */
	[[nodiscard]] std::optional<Progress> getProgress(uint32_t id) const;

	/** What the player is doing, as the set's rich presence script describes
	  * it (e.g. "Lives: 3 | Stage 2"). Empty if the set has no such script. */
	[[nodiscard]] std::string getRichPresence();

private:
	// EventListener
	bool signalEvent(const Event& event) override;

	std::string loadSet(const std::string& filename);
	void unloadSet();
	void stopAutoload();
	std::string loadSetForInsertedGame();
	void evaluateFrame();

	// The main RAM, as the achievement addresses see it (see above).
	struct MainRam {
		// A memory mapper: its segments one after the other.
		Debuggable* mapper = nullptr;
		// Otherwise the plain RAM, as one or more blocks in the Z80's
		// address space.
		struct Block {
			Debuggable* ram;
			unsigned base, size;
		};
		std::vector<Block> blocks;

		[[nodiscard]] bool empty() const { return !mapper && blocks.empty(); }
		[[nodiscard]] uint8_t read(uint32_t address) const;
	};
	[[nodiscard]] MainRam findMainRam() const;

	struct Unlock {
		uint32_t id;
		std::string date;
	};
	[[nodiscard]] std::vector<Unlock> loadUnlocks() const;
	void saveUnlock(Achievement& achievement) const;
	void handleEvent(const rc_runtime_event_t& event);

	static uint32_t peekCallback(uint32_t address, uint32_t numBytes, void* userData);
	static void eventCallback(const rc_runtime_event_t* event);

private:
	MSXMotherBoard& motherBoard;
	std::unique_ptr<AchievementsCmd> command;
	std::unique_ptr<rc_runtime_t> runtime;
	std::string title;
	std::vector<Achievement> achievements;
	MainRam mainRam; // while a set is loaded
	VDP* vdp = nullptr; // while a set is loaded
	EmuTime lastFrameStart = EmuTime::zero();
	std::string autoloadResult;
	uint32_t gameId = 0;
	bool hasRichPresence = false;
	bool autoloadActive = false;
};

} // namespace openmsx

#endif
