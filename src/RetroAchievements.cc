#include "RetroAchievements.hh"

#include "Command.hh"
#include "CommandException.hh"
#include "Debuggable.hh"
#include "Debugger.hh"
#include "Event.hh"
#include "EventDistributor.hh"
#include "File.hh"
#include "FileContext.hh"
#include "FileException.hh"
#include "FileOperations.hh"
#include "MSXCliComm.hh"
#include "MSXMemoryMapperBase.hh"
#include "MSXMotherBoard.hh"
#include "MSXRam.hh"
#include "Reactor.hh"
#include "TclObject.hh"
#include "VDP.hh"

#include "join.hh"
#include "narrow.hh"
#include "one_of.hh"
#include "stl.hh"
#include "strCat.hh"

#include "3rdparty/rcheevos/include/rc_api_runtime.h"
#include "3rdparty/rcheevos/include/rc_consoles.h"
#include "3rdparty/rcheevos/include/rc_runtime.h"
#include "3rdparty/rcheevos/src/rhash/md5.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <charconv>
#include <ctime>
#include <fstream>
#include <span>

namespace openmsx {

// Achievement that the server adds to every set for an emulator it does not
// know. It is not part of the game's set.
static constexpr uint32_t UNKNOWN_EMULATOR_WARNING_ID = 101000001;

// Where the unlocked achievements are kept (below the persistent dir).
static constexpr std::string_view UNLOCKS_DIR = "achievements";

// Where autoload looks for <md5>.json (below the user and system data dirs).
static constexpr std::string_view SETS_DIR = "achievements";

[[nodiscard]] static std::string md5OfFile(const std::string& filename)
{
	File file(filename); // also unpacks .gz and .zip, as RetroAchievements does
	auto data = file.mmap<uint8_t>();
	md5_state_t state;
	md5_init(&state);
	md5_append(&state, data.data(), narrow<int>(data.size()));
	std::array<md5_byte_t, 16> digest;
	md5_finish(&state, digest.data());
	std::string result;
	for (auto b : digest) {
		static constexpr std::string_view HEX = "0123456789abcdef";
		result += HEX[b >> 4];
		result += HEX[b & 15];
	}
	return result;
}

// rcheevos calls the event handler without user data.
static RetroAchievements* current = nullptr;

class AchievementsCmd final : public Command
{
public:
	AchievementsCmd(MSXMotherBoard& motherBoard, RetroAchievements& ra_)
		: Command(motherBoard.getCommandController(), "achievements")
		, ra(ra_) {}

	void execute(std::span<const TclObject> tokens, TclObject& result) override
	{
		checkNumArgs(tokens, AtLeast{2}, "subcommand ?arg ...?");
		auto sub = tokens[1].getString();
		if (sub == "load") {
			checkNumArgs(tokens, 3, "load filename");
			result = ra.load(userFileContext().resolve(tokens[2].getString()));
		} else if (sub == "autoload") {
			checkNumArgs(tokens, 2, "autoload");
			result = ra.autoload();
		} else if (sub == "unload") {
			checkNumArgs(tokens, 2, "unload");
			ra.unload();
		} else if (sub == "list") {
			checkNumArgs(tokens, 2, "list");
			for (const auto& a : ra.getAchievements()) {
				result.addListElement(TclObject(makeTclList(
					a.id, a.unlocked ? "unlocked" : "locked", a.points,
					a.title, a.description)));
			}
		} else if (sub == "status") {
			checkNumArgs(tokens, 2, "status");
			std::string s;
			if (!ra.isActive()) {
				s = "no achievement set loaded";
			} else {
				const auto& all = ra.getAchievements();
				auto n = std::ranges::count_if(all, &RetroAchievements::Achievement::unlocked);
				s = strCat(ra.getTitle(), ": ", n, " of ", all.size(), " unlocked");
			}
			if (ra.isAutoload()) {
				strAppend(s, " (autoload: ", ra.getAutoloadResult(), ')');
			}
			result = s;
		} else {
			throw CommandException("Unknown subcommand: ", sub);
		}
	}

	[[nodiscard]] std::string help(std::span<const TclObject> /*tokens*/) const override
	{
		return "achievements load <file>   load a RetroAchievements set (JSON) and detect its\n"
		       "                           achievements while playing (nothing is sent anywhere)\n"
		       "achievements autoload      load the set for the inserted game, now and at each boot,\n"
		       "                           from share/achievements/<md5>.json\n"
		       "achievements unload        stop detecting achievements (also stops autoload)\n"
		       "achievements status        show how many achievements are unlocked\n"
		       "achievements list          list the achievements: id, state, points, title, description\n";
	}

	void tabCompletion(std::vector<std::string>& tokens) const override
	{
		if (tokens.size() == 2) {
			completeString(tokens, std::array<std::string_view, 5>{"load", "autoload", "unload", "status", "list"});
		} else if (tokens.size() == 3 && tokens[1] == "load") {
			completeFileName(tokens, userFileContext());
		}
	}

private:
	RetroAchievements& ra;
};

RetroAchievements::RetroAchievements(MSXMotherBoard& motherBoard_)
	: motherBoard(motherBoard_)
	, command(std::make_unique<AchievementsCmd>(motherBoard, *this))
{
}

RetroAchievements::~RetroAchievements()
{
	unload();
}

std::string RetroAchievements::load(const std::string& filename)
{
	auto msg = loadSet(filename); // only stop autoload when this succeeded
	stopAutoload();
	return msg;
}

std::string RetroAchievements::autoload()
{
	if (!autoloadActive) {
		motherBoard.getReactor().getEventDistributor().registerEventListener(
			EventType::BOOT, *this);
		autoloadActive = true;
	}
	return loadSetForInsertedGame();
}

void RetroAchievements::unload()
{
	stopAutoload();
	unloadSet();
}

void RetroAchievements::stopAutoload()
{
	if (!autoloadActive) return;
	motherBoard.getReactor().getEventDistributor().unregisterEventListener(
		EventType::BOOT, *this);
	autoloadActive = false;
}

std::string RetroAchievements::loadSetForInsertedGame()
{
	// First the cartridges, then the disks, then the cassette. Other media
	// (hard disk, laserdisc, ...) are not used.
	static constexpr int OTHER = 3;
	auto order = [](std::string_view name) {
		return name.starts_with("cart")  ? 0
		     : name.starts_with("disk")  ? 1
		     : name == "cassetteplayer"  ? 2
		     : OTHER;
	};
	auto providers = to_vector(motherBoard.getMediaProviders());
	std::ranges::stable_sort(providers, {}, [&](const auto& p) { return order(p.name); });

	std::vector<std::string> checked;
	for (const auto& [name, provider] : providers) {
		if (order(name) == OTHER) break;
		TclObject info;
		provider->getMediaInfo(info);
		auto target = info.getOptionalDictValue(TclObject("target"));
		if (!target || target->getString().empty()) continue;
		if (auto type = info.getOptionalDictValue(TclObject("type"))) {
			// no extensions, empty drives, dir-as-disk, ...
			if (type->getString() != one_of("rom", "file")) continue;
		}
		std::string md5;
		try {
			md5 = md5OfFile(std::string(target->getString()));
		} catch (FileException&) {
			continue;
		}
		std::string setFile;
		try {
			setFile = systemFileContext().resolve(strCat(SETS_DIR, '/', md5, ".json"));
		} catch (FileException&) {
			checked.push_back(strCat(name, ' ', md5));
			continue;
		}
		autoloadResult = loadSet(setFile);
		return autoloadResult;
	}
	unloadSet();
	autoloadResult = checked.empty()
		? std::string("no game inserted")
		: strCat("no achievement set for ", join(checked, ", "));
	return autoloadResult;
}

std::string RetroAchievements::loadSet(const std::string& filename)
{
	File file(filename);
	auto json = file.mmap<char>();
	std::string body(json.begin(), json.end());

	rc_api_server_response_t serverResponse = {};
	serverResponse.body = body.c_str();
	serverResponse.body_length = body.size();
	serverResponse.http_status_code = 200;
	rc_api_fetch_game_data_response_t response = {};
	int r = rc_api_process_fetch_game_data_server_response(&response, &serverResponse);
	if (r != RC_OK) {
		rc_api_destroy_fetch_game_data_response(&response);
		throw CommandException("Can't parse achievement set ", filename, ": ", rc_error_str(r));
	}
	if (response.console_id != RC_CONSOLE_MSX) {
		rc_api_destroy_fetch_game_data_response(&response);
		throw CommandException("Not an MSX achievement set: ", filename);
	}

	auto* newVdp = dynamic_cast<VDP*>(motherBoard.findDevice("VDP"));
	if (!newVdp) {
		rc_api_destroy_fetch_game_data_response(&response);
		throw CommandException("This machine has no VDP");
	}

	unloadSet();
	gameId = response.id;
	auto unlocks = loadUnlocks();

	auto rt = std::make_unique<rc_runtime_t>();
	rc_runtime_init(rt.get());
	unsigned failed = 0;
	for (const auto& a : std::span(response.achievements, response.num_achievements)) {
		if (a.id == UNKNOWN_EMULATOR_WARNING_ID) continue;
		if (a.category != RC_ACHIEVEMENT_CATEGORY_CORE) continue;
		auto it = std::ranges::find(unlocks, a.id, &Unlock::id);
		bool done = it != unlocks.end();
		if (!done &&
		    rc_runtime_activate_achievement(rt.get(), a.id, a.definition, nullptr, 0) != RC_OK) {
			++failed;
			continue;
		}
		achievements.push_back(Achievement{a.id, a.points, a.title, a.description,
		                                   done, done ? it->date : std::string{}});
	}
	title = response.title ? response.title : "";
	hasRichPresence = response.rich_presence_script && *response.rich_presence_script &&
		rc_runtime_activate_richpresence(rt.get(), response.rich_presence_script, nullptr, 0) == RC_OK;
	rc_api_destroy_fetch_game_data_response(&response);
	runtime = std::move(rt);
	mainRam = findMainRam();
	vdp = newVdp;
	lastFrameStart = vdp->getFrameStartTime();
	motherBoard.getReactor().getEventDistributor().registerEventListener(
		EventType::FINISH_FRAME, *this);

	auto n = std::ranges::count_if(achievements, &Achievement::unlocked);
	auto msg = strCat("Loaded ", achievements.size(), " achievements for ", title,
	                  " (", n, " unlocked)");
	if (failed) strAppend(msg, " (", failed, " could not be parsed)");
	if (mainRam.empty()) {
		motherBoard.getMSXCliComm().printWarning(
			"This machine has no main RAM that achievement sets can use: "
			"no achievements will be detected.");
	}
	return msg;
}

void RetroAchievements::unloadSet()
{
	if (vdp) {
		motherBoard.getReactor().getEventDistributor().unregisterEventListener(
			EventType::FINISH_FRAME, *this);
		vdp = nullptr;
	}
	if (runtime) {
		rc_runtime_destroy(runtime.get());
		runtime.reset();
	}
	achievements.clear();
	mainRam = {};
	title.clear();
	gameId = 0;
	hasRichPresence = false;
}

std::vector<RetroAchievements::Unlock> RetroAchievements::loadUnlocks() const
{
	std::vector<Unlock> result;
	auto filename = userFileContext(UNLOCKS_DIR).resolveCreate(strCat(gameId, ".txt"));
	if (!FileOperations::isRegularFile(filename)) return result;
	try {
		File file(filename);
		auto data = file.mmap<char>();
		std::string_view text(data.data(), data.size());
		while (!text.empty()) {
			auto eol = text.find('\n');
			auto line = text.substr(0, eol);
			text = (eol == std::string_view::npos) ? std::string_view{} : text.substr(eol + 1);
			uint32_t id = 0;
			auto [ptr, ec] = std::from_chars(line.data(), line.data() + line.size(), id);
			if (ec != std::errc{} || ptr == line.data()) continue;
			// id <tab> date <tab> title
			auto rest = line.substr(ptr - line.data());
			std::string date;
			if (rest.starts_with('\t')) {
				rest.remove_prefix(1);
				date = rest.substr(0, rest.find('\t'));
			}
			result.push_back(Unlock{id, std::move(date)});
		}
	} catch (FileException& e) {
		motherBoard.getMSXCliComm().printWarning(
			"Couldn't read unlocked achievements: ", e.getMessage());
	}
	return result;
}

void RetroAchievements::saveUnlock(Achievement& achievement) const
{
	auto filename = userFileContext(UNLOCKS_DIR).resolveCreate(strCat(gameId, ".txt"));
	std::ofstream file;
	FileOperations::openOfStream(file, filename, std::ios::app);
	std::array<char, 32> date{};
	auto now = std::time(nullptr);
	std::strftime(date.data(), date.size(), "%Y-%m-%d %H:%M:%S", std::localtime(&now));
	achievement.unlockDate = date.data();
	file << achievement.id << '\t' << achievement.unlockDate << '\t' << achievement.title << '\n';
	if (!file) {
		motherBoard.getMSXCliComm().printWarning(
			"Couldn't save unlocked achievement to ", filename);
	}
}

bool RetroAchievements::signalEvent(const Event& event)
{
	if (getType(event) == EventType::BOOT) {
		// The inserted game may have changed (and progress starts again).
		motherBoard.getMSXCliComm().printInfo(
			strCat("Achievements: ", loadSetForInsertedGame()));
		return false;
	}

	// Also other video sources (V9990, laserdisc) and fake frames (interleaved
	// black frames) send this event: only evaluate once per VDP frame.
	auto frameStart = vdp->getFrameStartTime();
	if (frameStart != lastFrameStart) {
		lastFrameStart = frameStart;
		evaluateFrame();
	}
	return false;
}

void RetroAchievements::evaluateFrame()
{
	if (!runtime) return;
	if (mainRam.empty()) return;
	current = this;
	rc_runtime_do_frame(runtime.get(), eventCallback, peekCallback, &mainRam, nullptr);
	current = nullptr;
}

std::optional<RetroAchievements::Progress> RetroAchievements::getProgress(uint32_t id) const
{
	if (!runtime) return {};
	unsigned value = 0, target = 0;
	if (!rc_runtime_get_achievement_measured(runtime.get(), id, &value, &target) || target == 0) {
		return {};
	}
	std::array<char, 32> buf{};
	rc_runtime_format_achievement_measured(runtime.get(), id, buf.data(), buf.size());
	return Progress{value, target, buf.data()};
}

std::string RetroAchievements::getRichPresence()
{
	if (!runtime || !hasRichPresence) return {};
	if (mainRam.empty()) return {};
	std::array<char, 256> buf{};
	rc_runtime_get_richpresence(runtime.get(), buf.data(), buf.size(), peekCallback, &mainRam, nullptr);
	return buf.data();
}

void RetroAchievements::handleEvent(const rc_runtime_event_t& event)
{
	if (event.type != RC_RUNTIME_EVENT_ACHIEVEMENT_TRIGGERED) return;
	auto it = std::ranges::find(achievements, event.id, &Achievement::id);
	if (it == achievements.end()) return;
	if (it->unlocked) return;
	it->unlocked = true;
	saveUnlock(*it);
	motherBoard.getMSXCliComm().printInfo(
		strCat("Achievement unlocked: ", it->title, " - ", it->description,
		       " (", it->points, " points)"));
}

uint8_t RetroAchievements::MainRam::read(uint32_t address) const
{
	if (mapper) {
		return (address < mapper->getSize()) ? mapper->read(address) : 0;
	}
	// Plain RAM is read as a memory mapper in the state the BIOS leaves it
	// in: segment 0 in page 3, segment 1 in page 2, and so on.
	if (address >= 0x10000) return 0;
	auto segment = address >> 14;
	auto z80Address = ((3 - segment) << 14) | (address & 0x3fff);
	for (const auto& b : blocks) {
		if ((z80Address - b.base) < b.size) return b.ram->read(z80Address - b.base);
	}
	return 0;
}

RetroAchievements::MainRam RetroAchievements::findMainRam() const
{
	MainRam result;
	auto& debugger = motherBoard.getDebugger();
	if (dynamic_cast<MSXMemoryMapperBase*>(motherBoard.findDevice("Main RAM"))) {
		result.mapper = debugger.findDebuggable("Main RAM");
		return result;
	}
	// e.g. "Main RAM", or "Main RAM page 0, 1" and "Main RAM page 2, 3"
	for (const auto& [name, debuggable] : debugger.getDebuggables()) {
		if (!name.starts_with("Main RAM")) continue;
		if (const auto* ram = dynamic_cast<const MSXRam*>(motherBoard.findDevice(name))) {
			unsigned base = 0, size = 0;
			ram->getVisibleMemRegion(base, size);
			result.blocks.push_back({debuggable, base, size});
		}
	}
	return result;
}

uint32_t RetroAchievements::peekCallback(uint32_t address, uint32_t numBytes, void* userData)
{
	const auto& ram = *static_cast<const MainRam*>(userData);
	uint32_t value = 0;
	for (uint32_t i = 0; i < numBytes; ++i) {
		value |= uint32_t(ram.read(address + i)) << (8 * i); // little endian, as rcheevos expects
	}
	return value;
}

void RetroAchievements::eventCallback(const rc_runtime_event_t* event)
{
	assert(current);
	current->handleEvent(*event);
}

} // namespace openmsx
