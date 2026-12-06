#ifndef INPUTEVENTGENERATOR_HH
#define INPUTEVENTGENERATOR_HH

#include "BooleanSetting.hh"
#include "Command.hh"
#include "EventListener.hh"
#include "JoystickManager.hh"
#include "Pluggable.hh"
#include "ReadOnlySetting.hh"

#include "SDLKey.hh"
#include <SDL3/SDL.h>

#include <cstdint>
#include <optional>
#include <string_view>

namespace openmsx {

class CommandController;
class GlobalCommandController;
class EventDistributor;

class InputEventGenerator final : private EventListener
{
public:
	InputEventGenerator(GlobalCommandController& commandController,
	                    EventDistributor& eventDistributor);
	InputEventGenerator(const InputEventGenerator&) = delete;
	InputEventGenerator(InputEventGenerator&&) = delete;
	InputEventGenerator& operator=(const InputEventGenerator&) = delete;
	InputEventGenerator& operator=(InputEventGenerator&&) = delete;
	~InputEventGenerator();

	/** Wait for event(s) and handle it.
	  * This method should be called from the main thread.
	  */
	void wait();

	/** Input Grab on or off */
	[[nodiscard]] BooleanSetting& getGrabInput() { return grabInput; }
	/** Must be called when 'grabinput' or 'fullscreen' setting changes. */
	void updateGrab(bool grab);

	/** The input layer that is active while the mouse is captured. */
	static constexpr std::string_view MOUSE_CAPTURE_LAYER = "mouse_capture";

	[[nodiscard]] BooleanSetting& getAutoMouseCapture() { return autoMouseCapture; }
	[[nodiscard]] ReadOnlySetting& getMouseCaptureState() { return mouseCaptureState; }
	/** How a click in the MSX display captures the host mouse: not at
	  * all, for its motion (relative mouse mode: the host pointer is
	  * hidden and can't leave the window), or for its position (the host
	  * pointer is confined to the window).
	  */
	[[nodiscard]] Pluggable::HostMouse getMouseCaptureMode() const { return mouseCaptureMode; }
	[[nodiscard]] bool isMouseCaptureMode() const { return mouseCaptureMode != Pluggable::HostMouse::NONE; }
	[[nodiscard]] bool isMouseCaptured() const { return mouseCaptured; }
	void setMouseCaptureMode(Pluggable::HostMouse mode);
	[[nodiscard]] bool captureMouse();
	void releaseMouse();

	/** Poll for SDL events and dispatch them.
	  * @param timeoutMs If provided, wait up to this many milliseconds for
	  *        the first event using SDL_WaitEventTimeout(). Subsequent
	  *        events in the same batch use SDL_PollEvent(). If nullopt,
	  *        uses SDL_PollEvent() for all events (non-blocking).
	  */
	void poll(std::optional<int> timeoutMs = {});

	[[nodiscard]] JoystickManager& getJoystickManager() { return joystickManager; }

	void initializeGrab() const;

private:
	void startTextInput();
	void handle(SDL_Event& evt);
	void handleKeyDown(SDL_KeyboardEvent key, uint32_t unicode);
	void splitText(uint64_t timestamp, const char* utf8);
	void setGrabInput(bool grab) const;
	void updateMouseCaptureState();

	// EventListener
	bool signalEvent(const Event& event) override;

	GlobalCommandController& commandController;
	EventDistributor& eventDistributor;
	JoystickManager joystickManager;
	BooleanSetting grabInput;
	BooleanSetting autoMouseCapture;
	ReadOnlySetting mouseCaptureState;
	Pluggable::HostMouse mouseCaptureMode = Pluggable::HostMouse::NONE;
	bool mouseCaptured = false;

	struct EscapeGrabCmd final : Command {
		explicit EscapeGrabCmd(CommandController& commandController);
		void execute(std::span<const TclObject> tokens, TclObject& result) override;
		[[nodiscard]] std::string help(std::span<const TclObject> tokens) const override;
	} escapeGrabCmd;

	enum EscapeGrabState : uint8_t {
		ESCAPE_GRAB_WAIT_CMD,
		ESCAPE_GRAB_WAIT_LOST,
		ESCAPE_GRAB_WAIT_GAIN
	} escapeGrabState = ESCAPE_GRAB_WAIT_CMD;

	// OsdControl
	void setNewOsdControlButtonState(unsigned newState);
	void triggerOsdControlEventsFromJoystickAxisMotion(unsigned axis, int value);
	void triggerOsdControlEventsFromJoystickHat(int value);
	void osdControlChangeButton(bool down, unsigned changedButtonMask);
	void triggerOsdControlEventsFromJoystickButtonEvent(unsigned button, bool down);
	void triggerOsdControlEventsFromKeyEvent(SDLKey key, bool repeat);

private:
	unsigned osdControlButtonsState = unsigned(~0); // 0 is pressed, 1 is released
	bool sendQuit = false; // only send QuitEvent once

	// fractional part of the relative mouse motion, not yet passed on
	float motionFractionX = 0.0f;
	float motionFractionY = 0.0f;

	// only for Android
	static inline bool androidButtonA = false;
	static inline bool androidButtonB = false;
};

} // namespace openmsx

#endif
