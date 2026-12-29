#include "ColecoJoystick.hh"

#include "CommandController.hh"
#include "Event.hh"
#include "JoystickManager.hh"
#include "MSXEventDistributor.hh"
#include "StateChange.hh"
#include "StateChangeDistributor.hh"
#include "serialize.hh"
#include "serialize_meta.hh"

#include "ranges.hh"
#include "unreachable.hh"
#include "xrange.hh"

#include <algorithm>

namespace openmsx {

TclObject ColecoJoystick::getDefaultConfig(JoystickId joyId, const JoystickManager& joystickManager)
{
	auto buttons = joystickManager.getNumButtons(joyId);
	if (!buttons) return {};

	auto joy = joyId.str();
	TclObject result(TclObject::MakeDictTag{},
		"UP",    makeTclList(tmpStrCat(joy, " -axis1"), tmpStrCat(joy, " hat0 up")),
		"DOWN",  makeTclList(tmpStrCat(joy, " +axis1"), tmpStrCat(joy, " hat0 down")),
		"LEFT",  makeTclList(tmpStrCat(joy, " -axis0"), tmpStrCat(joy, " hat0 left")),
		"RIGHT", makeTclList(tmpStrCat(joy, " +axis0"), tmpStrCat(joy, " hat0 right")));
	// Fire buttons first, then the keypad keys most games use: '1'/'2' to
	// select the game variant, '*'/'#' to restart or pause. The other keys
	// get an explicitly empty list: they exist, but have no default binding.
	static constexpr std::array<std::string_view, 6> buttonKeys = {
		"L", "R", "1", "2", "*", "#"
	};
	for (auto key : subspan(keyNames, 4)) { // skip the directions
		auto it = std::ranges::find(buttonKeys, key);
		auto b = std::distance(buttonKeys.begin(), it);
		result.addDictKeyValue(key, (it != buttonKeys.end() && size_t(b) < *buttons)
			? makeTclList(tmpStrCat(joy, " button", b))
			: makeTclList());
	}
	return result;
}

// The host keys of the two controllers, in the order of 'keyNames'.
struct HostKeys {
	std::string_view key;
	std::array<std::string_view, 4> inputs;
};
using HostKeyTable = std::array<HostKeys, ColecoJoystick::NUM_BUTTONS>;
static constexpr HostKeyTable hostKeys1 = {{
	{"UP",    {"keyb Up"}},
	{"DOWN",  {"keyb Down"}},
	{"LEFT",  {"keyb Left"}},
	{"RIGHT", {"keyb Right"}},
	{"L",     {"keyb Space", "keyb Right Ctrl"}},
	// LALT/RALT: SDL's own names for these keys differ per platform (e.g. "Left Option")
	{"R",     {"keyb LALT", "keyb RALT", "keyb Right Shift"}},
	{"0",     {"keyb 0", "keyb Keypad 0"}},
	{"1",     {"keyb 1", "keyb Keypad 1"}},
	{"2",     {"keyb 2", "keyb Keypad 2"}},
	{"3",     {"keyb 3", "keyb Keypad 3"}},
	{"4",     {"keyb 4", "keyb Keypad 4"}},
	{"5",     {"keyb 5", "keyb Keypad 5"}},
	{"6",     {"keyb 6", "keyb Keypad 6"}},
	{"7",     {"keyb 7", "keyb Keypad 7"}},
	{"8",     {"keyb 8", "keyb Keypad 8"}},
	{"9",     {"keyb 9", "keyb Keypad 9"}},
	// '*': AZERTY layouts have a '*' key, and no '-' key (SDL reports the
	// key with '-' on it as '6', see SDL_HINT_KEYCODE_OPTIONS in main.cc)
	{"*",     {"keyb -", "keyb *", "keyb Keypad *", "keyb Keypad -"}},
	{"#",     {"keyb =", "keyb Keypad /", "keyb Keypad +"}},
}};
static constexpr HostKeyTable hostKeys2 = {{
	{"UP",    {"keyb W"}},
	{"DOWN",  {"keyb S"}},
	{"LEFT",  {"keyb A"}},
	{"RIGHT", {"keyb D"}},
	{"L",     {"keyb Left Ctrl"}},
	{"R",     {"keyb Left Shift"}},
	{"0",     {"keyb U"}},
	{"1",     {"keyb V"}},
	{"2",     {"keyb B"}},
	{"3",     {"keyb N"}},
	{"4",     {"keyb F"}},
	{"5",     {"keyb G"}},
	{"6",     {"keyb H"}},
	{"7",     {"keyb R"}},
	{"8",     {"keyb T"}},
	{"9",     {"keyb Y"}},
	{"*",     {"keyb J"}},
	{"#",     {"keyb M"}},
}};
static constexpr bool inKeyNameOrder(const HostKeyTable& table)
{
	return std::ranges::equal(table, ColecoJoystick::keyNames, {}, &HostKeys::key);
}
static_assert(inKeyNameOrder(hostKeys1));
static_assert(inKeyNameOrder(hostKeys2));

TclObject ColecoJoystick::getHostKeyConfig(uint8_t id)
{
	const auto& table = (id == 1) ? hostKeys1 : hostKeys2;
	TclObject result(TclObject::MakeDictTag{});
	for (const auto& [key, inputs] : table) {
		TclObject list;
		for (auto input : inputs) {
			if (!input.empty()) list.addListElement(input);
		}
		result.addDictKeyValue(key, list);
	}
	return result;
}

TclObject ColecoJoystick::getInitialConfig() const
{
	auto hostKeys = getHostKeyConfig(id);
	auto hostJoystick = getDefaultConfig(JoystickId(id - 1), joystickManager);
	TclObject result(TclObject::MakeDictTag{});
	for (auto key : keyNames) {
		TclObject list;
		for (const auto& config : {hostKeys, hostJoystick}) {
			if (auto inputs = config.getOptionalDictValue(TclObject(key))) {
				for (auto input : *inputs) list.addListElement(input);
			}
		}
		result.addDictKeyValue(key, list);
	}
	return result;
}

ColecoJoystick::ColecoJoystick(CommandController& commandController_,
                               MSXEventDistributor& eventDistributor_,
                               StateChangeDistributor& stateChangeDistributor_,
                               JoystickManager& joystickManager_,
                               uint8_t id_)
	: commandController(commandController_)
	, eventDistributor(eventDistributor_)
	, stateChangeDistributor(stateChangeDistributor_)
	, joystickManager(joystickManager_)
	, configSetting(commandController, tmpStrCat("colecojoystick", id_, "_config"),
		"colecojoystick mapping configuration", "")
	, description(strCat("ColecoVision controller ", id_, ". Mapping is fully configurable."))
	, id(id_)
{
	configSetting.setDefaultValue(getInitialConfig());
	configSetting.setChecker([this](const TclObject& newValue) {
		this->checkJoystickConfig(newValue); });
	try {
		// fill in 'bindings'
		checkJoystickConfig(configSetting.getValue());
	} catch (MSXException& /*e*/) {
		configSetting.setValue(getInitialConfig());
	}
	joystickManager.attach(*this);
}

ColecoJoystick::~ColecoJoystick()
{
	joystickManager.detach(*this);
	if (isPluggedIn()) {
		ColecoJoystick::unplugHelper(EmuTime::dummy());
	}
}

void ColecoJoystick::checkJoystickConfig(const TclObject& newValue)
{
	auto newBindings = parseBooleanInputBindings(
		commandController.getInterpreter(), newValue, keyNames);

	// only change current bindings when parsing was fully successful
	copy_to_range(newBindings, bindings);
}

// Pluggable
zstring_view ColecoJoystick::getName() const
{
	switch (id) {
		case 1: return "colecojoystick1";
		case 2: return "colecojoystick2";
		default: UNREACHABLE;
	}
}

zstring_view ColecoJoystick::getDescription() const
{
	return description;
}

void ColecoJoystick::plugHelper(Connector& /*connector*/, EmuTime /*time*/)
{
	eventDistributor.registerEventListener(*this);
	stateChangeDistributor.registerListener(*this);
}

void ColecoJoystick::unplugHelper(EmuTime /*time*/)
{
	stateChangeDistributor.unregisterListener(*this);
	eventDistributor.unregisterEventListener(*this);
}


// JoystickDevice
uint8_t ColecoJoystick::peek(EmuTime /*time*/) const
{
	return pin8 ? 0x3F : (status & 0x3F);
}

void ColecoJoystick::write(uint8_t value, EmuTime /*time*/)
{
	pin8 = (value & 0x04) != 0;
}


// MSXEventListener
void ColecoJoystick::signalMSXEvent(const Event& event,
                                    EmuTime time) noexcept
{
	unsigned press = 0;
	unsigned release = 0;

	auto getJoyDeadThreshold = [&](JoystickId joyId) {
		return joystickManager.getJoyDeadThreshold(joyId);
	};
	for (auto i : xrange(NUM_BUTTONS)) {
		for (const auto& binding : bindings[i]) {
			if (auto onOff = match(binding, event, getJoyDeadThreshold)) {
				(*onOff ? press : release) |= 1u << i;
			}
		}
	}

	if (((status & ~press) | release) != status) {
		stateChangeDistributor.distributeNew<ColecoJoyState>(
			time, id, press, release);
	}
}

// StateChangeListener
void ColecoJoystick::signalStateChange(const StateChange& event)
{
	const auto* cjs = std::get_if<ColecoJoyState>(&event);
	if (!cjs) return;
	if (cjs->getId() != id) return;

	status = (status & ~cjs->getPress()) | cjs->getRelease();
}

void ColecoJoystick::stopReplay(EmuTime time) noexcept
{
	if (status != ALL_RELEASED) {
		unsigned release = ALL_RELEASED & ~status;
		stateChangeDistributor.distributeNew<ColecoJoyState>(
			time, id, 0u, release);
	}
}

// Observer<JoystickManager>
void ColecoJoystick::update(const JoystickManager& /*manager*/) noexcept
{
	// A host joystick was added or removed: the default mapping may change.
	configSetting.setDefaultValue(getInitialConfig());
}


template<typename Archive>
void ColecoJoystick::serialize(Archive& ar, unsigned /*version*/)
{
	ar.serialize("status", status);
	if constexpr (Archive::IS_LOADER) {
		if (isPluggedIn()) {
			plugHelper(*getConnector(), EmuTime::dummy());
		}
	}
	// no need to serialize 'pin8'
}
INSTANTIATE_SERIALIZE_METHODS(ColecoJoystick);
REGISTER_POLYMORPHIC_INITIALIZER(Pluggable, ColecoJoystick, "ColecoController");

} // namespace openmsx
