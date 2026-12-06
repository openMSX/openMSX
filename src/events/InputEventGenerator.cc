#include "InputEventGenerator.hh"

#include "Event.hh"
#include "EventDistributor.hh"
#include "EventDelay.hh"
#include "FileOperations.hh"
#include "GlobalCommandController.hh"
#include "GlobalSettings.hh"
#include "IntegerSetting.hh"
#include "MSXMotherBoard.hh"
#include "Reactor.hh"
#include "SDLKey.hh"

#include "one_of.hh"
#include "outer.hh"
#include "unreachable.hh"
#include "utf8_unchecked.hh"

#include <cmath>
#include <utility>

namespace openmsx {

InputEventGenerator::InputEventGenerator(GlobalCommandController& commandController_,
                                         EventDistributor& eventDistributor_)
	: commandController(commandController_)
	, eventDistributor(eventDistributor_)
	, joystickManager(eventDistributor.getReactor())
	, grabInput(
		commandController, "grabinput",
		"This setting controls if openMSX takes over mouse and keyboard input",
		false, Setting::Save::NO)
	, autoMouseCapture(commandController, "auto_mouse_capture",
		"Capture the host mouse on a click in the MSX display, when an MSX device "
		"that is controlled with it is connected", true)
	, mouseCaptureState(commandController, "mouse_capture",
		"Current mouse capture state: disabled, released or captured", TclObject("disabled"))
	, escapeGrabCmd(commandController)
{
	eventDistributor.registerEventListener(EventType::WINDOW, *this);
}

InputEventGenerator::~InputEventGenerator()
{
	eventDistributor.unregisterEventListener(EventType::WINDOW, *this);
}

void InputEventGenerator::wait()
{
	// SDL bug workaround
	if (!SDL_WasInit(SDL_INIT_VIDEO)) {
		SDL_Delay(100);
	}

	if (SDL_WaitEvent(nullptr)) {
		poll();
	}
}

void InputEventGenerator::startTextInput()
{
	// KEEP-SDL2: SDL3 only sends text input events (which we need for the
	// unicode value of key presses, see poll()) while text input is
	// started for a window. SDL2 did this by default. The ImGui backend
	// stops text input again when an ImGui text field loses focus, so
	// check this regularly.
	auto* window = SDL_GetWindowFromID(WindowEvent::getMainWindowId());
	if (!window || SDL_TextInputActive(window)) return;
	SDL_StartTextInput(window);
	eventDistributor.distributeEvent(TextInputStartedEvent());
}

void InputEventGenerator::poll(std::optional<int> timeoutMs)
{
	startTextInput();

	// Heuristic to emulate the old SDL1 behavior:
	//
	// SDL1 had a unicode field on each KEYDOWN event. In SDL2 that
	// information is moved to the (new) SDL_EVENT_TEXT_INPUT events.
	//
	// Though our MSX keyboard emulation code needs to relate KEYDOWN
	// events with the associated unicode. We try to mimic this by the
	// following heuristic:
	//   When two successive events in a single batch (so, the same
	//   invocation of poll()) are KEYDOWN followed by TEXTINPUT, then copy
	//   the unicode (of the first character) of the TEXT event to the
	//   KEYDOWN event.
	// Implementing this requires a lookahead of 1 event. So the code below
	// deals with a 'current' and a 'previous' event, and keeps track of
	// whether the previous event is still pending (not yet processed).
	//
	// In a previous version we also added the constraint that these two
	// consecutive events must have the same timestamp, but that had mixed
	// results:
	// - on Linux it worked fine
	// - on Windows the timestamps sometimes did not match
	// - on Mac the timestamps mostly did not match
	// So we removed this constraint.
	//
	// We also split SDL_EVENT_TEXT_INPUT events into (possibly) multiple KEYDOWN
	// events because a single event type makes it easier to handle higher
	// priority listeners that can block the event for lower priority
	// listener (console > hotkey > msx).

	SDL_Event event1, event2;
	auto* prev = &event1;
	auto* curr = &event2;
	bool pending = false;

	// For the first event, optionally wait with timeout. This allows
	// efficient blocking when the emulator is paused, waking immediately
	// on any SDL event (mouse, keyboard, etc.) or on timeout.
	auto getNextEvent = [&] {
		return timeoutMs
			? SDL_WaitEventTimeout(curr, *std::exchange(timeoutMs, {}))
			: SDL_PollEvent(curr);
	};

	while (getNextEvent()) {
		// Ignore SDL_EVENT_USER, used to wake SDL_WaitEventTimeout from other
		// threads (see Reactor::enterMainLoop).
		if (curr->type == SDL_EVENT_USER) {
			continue;
		}
		if (curr->type == one_of(SDL_EVENT_KEY_DOWN, SDL_EVENT_KEY_UP)) {
			curr->key.key = SDLKey::keycodeOrFromScancode(curr->key.key, curr->key.scancode);
		}
		if (pending) {
			pending = false;
			if ((prev->type == SDL_EVENT_KEY_DOWN) && (curr->type == SDL_EVENT_TEXT_INPUT)) {
				const char* utf8 = curr->text.text;
				auto unicode = utf8::unchecked::next(utf8);
				handleKeyDown(prev->key, unicode);
				if (unicode) { // possibly there are more characters
					splitText(curr->text.timestamp, utf8);
				}
				eventDistributor.distributeEvent(TextEvent(*curr));
				continue;
			} else {
				handle(*prev);
			}
		}
		if (curr->type == SDL_EVENT_KEY_DOWN) {
			pending = true;
			std::swap(curr, prev);
		} else {
			handle(*curr);
		}
	}
	if (pending) {
		handle(*prev);
	}
}

void InputEventGenerator::setNewOsdControlButtonState(unsigned newState)
{
	unsigned deltaState = osdControlButtonsState ^ newState;
	using enum OsdControlEvent::Button;
	for (auto b : {LEFT, RIGHT, UP, DOWN, A, B}) {
		if (deltaState & (1 << std::to_underlying(b))) {
			if (newState & (1 << std::to_underlying(b))) {
				eventDistributor.distributeEvent(OsdControlReleaseEvent(b));
			} else {
				eventDistributor.distributeEvent(OsdControlPressEvent(b));
			}
		}
	}
	osdControlButtonsState = newState;
}

void InputEventGenerator::triggerOsdControlEventsFromJoystickAxisMotion(
	unsigned axis, int value)
{
	auto [neg_button, pos_button] = [&] {
		switch (axis) {
		using enum OsdControlEvent::Button;
		case 0:
			return std::pair{1u << std::to_underlying(LEFT),
			                 1u << std::to_underlying(RIGHT)};
		case 1:
			return std::pair{1u << std::to_underlying(UP),
			                 1u << std::to_underlying(DOWN)};
		default:
			// Ignore all other axis (3D joysticks and flight joysticks may
			// have more than 2 axis)
			return std::pair{0u, 0u};
		}
	}();

	if (value > 0) {
		// release negative button, press positive button
		setNewOsdControlButtonState(
			(osdControlButtonsState | neg_button) & ~pos_button);
	} else if (value < 0) {
		// press negative button, release positive button
		setNewOsdControlButtonState(
			(osdControlButtonsState | pos_button) & ~neg_button);
	} else {
		// release both buttons
		setNewOsdControlButtonState(
			osdControlButtonsState | neg_button | pos_button);
	}
}

void InputEventGenerator::triggerOsdControlEventsFromJoystickHat(int value)
{
	using enum OsdControlEvent::Button;
	unsigned dir = 0;
	if (!(value & SDL_HAT_UP   )) dir |= 1 << std::to_underlying(UP);
	if (!(value & SDL_HAT_DOWN )) dir |= 1 << std::to_underlying(DOWN);
	if (!(value & SDL_HAT_LEFT )) dir |= 1 << std::to_underlying(LEFT);
	if (!(value & SDL_HAT_RIGHT)) dir |= 1 << std::to_underlying(RIGHT);
	unsigned ab = osdControlButtonsState & ((1 << std::to_underlying(A)) |
	                                        (1 << std::to_underlying(B)));
	setNewOsdControlButtonState(ab | dir);
}

void InputEventGenerator::osdControlChangeButton(bool down, unsigned changedButtonMask)
{
	auto newButtonState = down
		? osdControlButtonsState & ~changedButtonMask
		: osdControlButtonsState | changedButtonMask;
	setNewOsdControlButtonState(newButtonState);
}

void InputEventGenerator::triggerOsdControlEventsFromJoystickButtonEvent(unsigned button, bool down)
{
	using enum OsdControlEvent::Button;
	osdControlChangeButton(
		down,
		((button & 1) ? (1 << std::to_underlying(B))
		              : (1 << std::to_underlying(A))));
}

void InputEventGenerator::triggerOsdControlEventsFromKeyEvent(SDLKey key, bool repeat)
{
	unsigned buttonMask = [&] {
		switch (key.keycode) {
		using enum OsdControlEvent::Button;
		case SDLK_LEFT:   return 1 << std::to_underlying(LEFT);
		case SDLK_RIGHT:  return 1 << std::to_underlying(RIGHT);
		case SDLK_UP:     return 1 << std::to_underlying(UP);
		case SDLK_DOWN:   return 1 << std::to_underlying(DOWN);
		case SDLK_SPACE:  return 1 << std::to_underlying(A);
		case SDLK_RETURN: return 1 << std::to_underlying(A);
		case SDLK_ESCAPE: return 1 << std::to_underlying(B);
		default: return 0;
		}
	}();
	if (buttonMask) {
		if (repeat) {
			osdControlChangeButton(!key.down, buttonMask);
		}
		osdControlChangeButton(key.down, buttonMask);
	}
}

static constexpr Uint16 normalizeModifier(SDL_Keycode sym, Uint16 mod)
{
	// Apparently modifier-keys also have the corresponding
	// modifier attribute set. See here for a discussion:
	//     https://github.com/openMSX/openMSX/issues/1202
	// As a solution, on pure modifier keys, we now clear the
	// modifier attributes.
	return (sym == one_of(SDLK_LCTRL, SDLK_LSHIFT, SDLK_LALT, SDLK_LGUI,
	                      SDLK_RCTRL, SDLK_RSHIFT, SDLK_RALT, SDLK_RGUI,
	                      SDLK_MODE))
		? 0
		: mod;
}

// KEEP-SDL2: With many layouts on Linux (X11 keysym ISO_Level3_Shift), SDL3
// reports the AltGr key as SDLK_MODE, and SDL_KMOD_MODE while it's held. SDL2
// reported it as SDLK_RALT and SDL_KMOD_RALT, so do the same (e.g. for the MSX
// CODE key).
static void altGrAsRightAlt(SDL_KeyboardEvent& key)
{
	if (SDL_GetKeyFromScancode(SDL_SCANCODE_RALT, SDL_KMOD_NONE, true) != SDLK_MODE) return;
	if (key.scancode == SDL_SCANCODE_RALT) key.key = SDLK_RALT;
	if (key.mod & SDL_KMOD_MODE) {
		key.mod = SDL_Keymod((key.mod & ~SDL_KMOD_MODE) | SDL_KMOD_RALT);
	}
}

void InputEventGenerator::handleKeyDown(SDL_KeyboardEvent key, uint32_t unicode)
{
	altGrAsRightAlt(key);
	/*if (PLATFORM_ANDROID && evt.key.keysym.sym == SDLK_WORLD_93) {
		event = JoystickButtonDownEvent(0, 0);
		triggerOsdControlEventsFromJoystickButtonEvent(
			0, false);
		androidButtonA = true;
	} else if (PLATFORM_ANDROID && evt.key.keysym.sym == SDLK_WORLD_94) {
		event = JoystickButtonDownEvent(0, 1);
		triggerOsdControlEventsFromJoystickButtonEvent(
			1, false);
		androidButtonB = true;
	} else*/ {
		SDL_Event evt;
		evt.key = SDL_KeyboardEvent{};
		memcpy(&evt.key, &key, sizeof(key));
		evt.key.mod = normalizeModifier(key.key, key.mod);
		evt.key.reserved = unicode;
		Event event = KeyDownEvent(evt);
		triggerOsdControlEventsFromKeyEvent(SDLKey::create(key.key, key.scancode, true, key.mod), key.repeat);
		eventDistributor.distributeEvent(std::move(event));
	}
}

void InputEventGenerator::splitText(uint64_t timestamp, const char* utf8)
{
	while (true) {
		auto unicode = utf8::unchecked::next(utf8);
		if (unicode == 0) return;
		eventDistributor.distributeEvent(
			KeyDownEvent::create_for_unicode(timestamp, unicode));
	}
}

void InputEventGenerator::handle(SDL_Event& evt)
{
	// This is different between e.g. KDE and GNOME (and probably others)
	// Sometimes SDL sends both:
	// * SDL_EVENT_QUIT and
	// * SDL_EVENT_WINDOW_CLOSE_REQUESTED-for-the-main-window.
	// Sometimes only one of these events. For both events openMSX should
	// exit, but we should only react to the first of these events, not
	// both.
	auto quitOnce = [&] -> std::optional<Event> {
		if (sendQuit) return {};
		sendQuit = true;
		return QuitEvent();
	};

	std::optional<Event> event;
	switch (evt.type) {
	case SDL_EVENT_KEY_UP:
		// Virtual joystick of SDL Android port does not have joystick
		// buttons. It has however up to 6 virtual buttons that can be
		// mapped to SDL keyboard events. Two of these virtual buttons
		// will be mapped to keys SDLK_WORLD_93 and 94 and are
		// interpreted here as joystick buttons (respectively button 0
		// and 1).
		// TODO Android code should be rewritten for SDL2
		/*if (PLATFORM_ANDROID && evt.key.keysym.sym == SDLK_WORLD_93) {
			event = JoystickButtonUpEvent(0, 0);
			triggerOsdControlEventsFromJoystickButtonEvent(0, true);
			androidButtonA = false;
		} else if (PLATFORM_ANDROID && evt.key.keysym.sym == SDLK_WORLD_94) {
			event = JoystickButtonUpEvent(0, 1);
			triggerOsdControlEventsFromJoystickButtonEvent(1, true);
			androidButtonB = false;
		} else*/ {
			altGrAsRightAlt(evt.key);
			SDL_Event e;
			e.key = SDL_KeyboardEvent{};
			memcpy(&e.key, &evt.key, sizeof(evt.key));
			e.key.mod = normalizeModifier(evt.key.key, evt.key.mod);
			e.key.reserved = 0; // unicode
			event = KeyUpEvent(e);
			bool down = false;
			bool repeat = false;
			triggerOsdControlEventsFromKeyEvent(SDLKey::create(e.key.key, e.key.scancode, down, e.key.mod), repeat);
		}
		break;
	case SDL_EVENT_KEY_DOWN:
		handleKeyDown(evt.key, 0);
		break;

	case SDL_EVENT_KEYMAP_CHANGED:
		event = KeyMapChangedEvent();
		break;

	case SDL_EVENT_MOUSE_BUTTON_UP:
		event = MouseButtonUpEvent(evt);
		break;
	case SDL_EVENT_MOUSE_BUTTON_DOWN:
		event = MouseButtonDownEvent(evt);
		break;
	case SDL_EVENT_MOUSE_WHEEL:
		event = MouseWheelEvent(evt);
		break;
	case SDL_EVENT_MOUSE_MOTION: {
		// KEEP-SDL2: SDL3 reports the relative motion with sub-pixel
		// precision. Like SDL2, only pass on whole pixels, and keep the
		// remaining fraction for the next event.
		auto wholePixels = [](float& rel, float& fraction) {
			fraction += rel;
			rel = std::trunc(fraction);
			fraction -= rel;
		};
		wholePixels(evt.motion.xrel, motionFractionX);
		wholePixels(evt.motion.yrel, motionFractionY);
		event = MouseMotionEvent(evt);
		if (auto* window = SDL_GL_GetCurrentWindow(); window && !isMouseCaptureMode() && SDL_GetWindowMouseGrab(window)) {
			int w, h;
			SDL_GetWindowSize(window, &w, &h);
			float x, y;
			SDL_GetMouseState(&x, &y);
			// There seems to be a bug in Windows in which the mouse can be locked on the right edge
			// only when moving fast to the right (not so fast actually) when grabbing is enabled
			// which stops generating mouse events
			// When moving to the left, events resume, and then moving even slower to the right fixes it
			// This only occurs when grabbing is explicitly enabled in windowed mode,
			// not in fullscreen mode (though not sure what happens with multiple monitors)
			// To reduce the impact of this bug, long range warping (e.g. to the middle of the window)
			// was attempted but that caused race conditions with fading in of gui elements
			// So, in the end it was decided that to go for the least kind of trouble
			// The value of 10 below is a heuristic value which seems to balance all factors
			// such as font size and the overall size of gui elements
			// and the speed of crossing virtual barriers
			static constexpr float MARGIN = 10;
			float xn = std::clamp(x, MARGIN, float(w - 1) - MARGIN);
			float yn = std::clamp(y, MARGIN, float(h - 1) - MARGIN);
			if (xn != x || yn != y) SDL_WarpMouseInWindow(window, xn, yn);
		}
		break;
	}
	case SDL_EVENT_JOYSTICK_BUTTON_UP:
		if (joystickManager.translateSdlInstanceId(evt)) {
			event = JoystickButtonUpEvent(evt);
			triggerOsdControlEventsFromJoystickButtonEvent(
				evt.jbutton.button, false);
		}
		break;
	case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
		if (joystickManager.translateSdlInstanceId(evt)) {
			event = JoystickButtonDownEvent(evt);
			triggerOsdControlEventsFromJoystickButtonEvent(
				evt.jbutton.button, true);
		}
		break;
	case SDL_EVENT_JOYSTICK_AXIS_MOTION: {
		if (auto joyId = joystickManager.translateSdlInstanceId(evt)) {
			event = JoystickAxisMotionEvent(evt);

			int threshold = joystickManager.getJoyDeadThreshold(*joyId);
			auto value = (evt.jaxis.value < -threshold) ? evt.jaxis.value
			           : (evt.jaxis.value >  threshold) ? evt.jaxis.value
			                                            : 0;
			triggerOsdControlEventsFromJoystickAxisMotion(
				evt.jaxis.axis, value);
		}
		break;
	}
	case SDL_EVENT_JOYSTICK_HAT_MOTION:
		if (auto joyId = joystickManager.translateSdlInstanceId(evt)) {
			event = JoystickHatEvent(evt);
			triggerOsdControlEventsFromJoystickHat(evt.jhat.value);
		}
		break;

	case SDL_EVENT_JOYSTICK_ADDED:
		joystickManager.add(evt.jdevice.which);
		break;

	case SDL_EVENT_JOYSTICK_REMOVED:
		joystickManager.remove(evt.jdevice.which);
		break;

	case SDL_EVENT_TEXT_INPUT:
		splitText(evt.text.timestamp, evt.text.text);
		event = TextEvent(evt);
		break;

	case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
		if (WindowEvent::isMainWindow(evt.window.windowID)) {
			event = quitOnce();
		} else {
			event = WindowEvent(evt);
		}
		break;

	case SDL_EVENT_DROP_FILE:
		event = FileDropEvent(
			FileOperations::getConventionalPath(evt.drop.data));
		break;

	case SDL_EVENT_QUIT:
		event = quitOnce();
		break;

	default:
		// SDL2 had a single window event type, SDL3 has a range of them.
		// Pass all of them on (e.g. ImGui needs them for its viewports).
		if ((SDL_EVENT_WINDOW_FIRST <= evt.type) && (evt.type <= SDL_EVENT_WINDOW_LAST)) {
			event = WindowEvent(evt);
		}
		break;
	}

#if 0
	if (event) {
		std::cerr << "SDL event converted to: " << toString(event) << '\n';
	} else {
		std::cerr << "SDL event was of unknown type, not converted to an openMSX event\n";
	}
#endif

	if (event) eventDistributor.distributeEvent(std::move(*event));
}


void InputEventGenerator::updateGrab(bool grab)
{
	// Relative mouse mode owns grabbing until explicitly released. In particular,
	// a hidden host pointer must not let hovering a GUI widget release it.
	if (isMouseCaptureMode()) return;
	escapeGrabState = ESCAPE_GRAB_WAIT_CMD;
	setGrabInput(grab);
}

void InputEventGenerator::updateMouseCaptureState()
{
	mouseCaptureState.setReadOnlyValue(TclObject(
		mouseCaptured ? "captured" : isMouseCaptureMode() ? "released" : "disabled"));
}

void InputEventGenerator::setMouseCaptureMode(Pluggable::HostMouse mode)
{
	if (mode == mouseCaptureMode) return;
	releaseMouse();
	mouseCaptureMode = mode;
	escapeGrabState = ESCAPE_GRAB_WAIT_CMD;
	if (isMouseCaptureMode()) setGrabInput(false);
	updateMouseCaptureState();
}

bool InputEventGenerator::captureMouse()
{
	if (!isMouseCaptureMode()) return false;
	if (mouseCaptured) return true;
	auto* window = SDL_GetWindowFromID(WindowEvent::getMainWindowId());
	if (!window || SDL_GetKeyboardFocus() != window) return false;
	if (!((mouseCaptureMode == Pluggable::HostMouse::RELATIVE)
	      ? SDL_SetWindowRelativeMouseMode(window, true)
	      : SDL_SetWindowMouseGrab(window, true))) {
		return false;
	}
	mouseCaptured = true;
	commandController.getHotKey().activateLayer(std::string(MOUSE_CAPTURE_LAYER), false);
	updateMouseCaptureState();
	return true;
}

void InputEventGenerator::releaseMouse()
{
	if (!mouseCaptured) return;
	mouseCaptured = false;
	commandController.getHotKey().deactivateLayer(MOUSE_CAPTURE_LAYER);
	if (auto* window = SDL_GetWindowFromID(WindowEvent::getMainWindowId())) {
		SDL_SetWindowRelativeMouseMode(window, false);
	}
	setGrabInput(false);
	// Queue releases behind any pending MSX mouse events. Sending them through
	// ImGui would swallow them; releasing the device directly would let delayed
	// button-down events press the buttons again later.
	if (auto* board = eventDistributor.getReactor().getMotherBoard()) {
		board->getEventDelay().releaseMouseButtons();
	}
	updateMouseCaptureState();
}

bool InputEventGenerator::signalEvent(const Event& event)
{
	std::visit(overloaded{
		[&](const WindowEvent& e) {
			const auto& evt = e.getSdlWindowEvent();
			if (e.isMainWindow() && evt.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
				releaseMouse();
			}
			if (e.isMainWindow() &&
			    evt.type == one_of(SDL_EVENT_WINDOW_FOCUS_GAINED, SDL_EVENT_WINDOW_FOCUS_LOST)) {
				switch (escapeGrabState) {
					case ESCAPE_GRAB_WAIT_CMD:
						// nothing
						break;
					case ESCAPE_GRAB_WAIT_LOST:
						if (evt.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
							escapeGrabState = ESCAPE_GRAB_WAIT_GAIN;
						}
						break;
					case ESCAPE_GRAB_WAIT_GAIN:
						if (evt.type == SDL_EVENT_WINDOW_FOCUS_GAINED) {
							escapeGrabState = ESCAPE_GRAB_WAIT_CMD;
						}
						setGrabInput(true);
						break;
					default:
						UNREACHABLE;
				}
			}
		},
		[](const EventBase&) {
			// correct but causes excessive clang compile-time
			// UNREACHABLE;
		}
	}, event);
	return false;
}

void InputEventGenerator::initializeGrab() const
{
	setGrabInput(!isMouseCaptureMode() && grabInput.getBoolean());
}

void InputEventGenerator::setGrabInput(bool grab) const
{
	if (auto* window = SDL_GetWindowFromID(WindowEvent::getMainWindowId())) {
		SDL_SetWindowMouseGrab(window, grab);
	}
}

// class EscapeGrabCmd

InputEventGenerator::EscapeGrabCmd::EscapeGrabCmd(
		CommandController& commandController_)
	: Command(commandController_, "escape_grab")
{
}

void InputEventGenerator::EscapeGrabCmd::execute(
	std::span<const TclObject> /*tokens*/, TclObject& /*result*/)
{
	auto& inputEventGenerator = OUTER(InputEventGenerator, escapeGrabCmd);
	if (inputEventGenerator.isMouseCaptureMode()) {
		inputEventGenerator.releaseMouse();
		return;
	}
	if (inputEventGenerator.grabInput.getBoolean()) {
		inputEventGenerator.escapeGrabState =
			InputEventGenerator::ESCAPE_GRAB_WAIT_LOST;
		inputEventGenerator.setGrabInput(false);
	}
}

std::string InputEventGenerator::EscapeGrabCmd::help(
	std::span<const TclObject> /*tokens*/) const
{
	return "Temporarily release input grab.";
}

} // namespace openmsx
