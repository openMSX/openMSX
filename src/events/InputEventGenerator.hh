// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef INPUTEVENTGENERATOR_HH
#define INPUTEVENTGENERATOR_HH

#include "BooleanSetting.hh"
#include "Command.hh"
#include "EventListener.hh"
#include "JoystickManager.hh"

#include "SDLKey.hh"
#include <SDL3/SDL.h>

#include <cstdint>
#include <optional>
#include <span>

#ifdef _WIN32
#include <vector>
#endif

namespace openmsx {

class CommandController;
class EventDistributor;

class InputEventGenerator final : private EventListener
{
public:
	InputEventGenerator(CommandController& commandController,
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
	void handleKeyDownWithText(const SDL_KeyboardEvent& key, std::span<const uint32_t> text);
	void splitText(uint64_t timestamp, const char* utf8);
	[[nodiscard]] bool takeDeadKey(uint16_t raw);
	void setGrabInput(bool grab) const;

	// EventListener
	bool signalEvent(const Event& event) override;

	EventDistributor& eventDistributor;
	JoystickManager joystickManager;
	BooleanSetting grabInput;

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

#ifdef _WIN32
	static bool SDLCALL windowsMessageHook(void* userdata, MSG* msg);
	// Scan codes (as in the 'raw' field of SDL's key events) of dead key
	// presses whose key events are still in SDL's queue.
	std::vector<uint16_t> deadKeyScanCodes;
#endif

	// only for Android
	static inline bool androidButtonA = false;
	static inline bool androidButtonB = false;
};

} // namespace openmsx

#endif
