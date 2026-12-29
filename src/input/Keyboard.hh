#ifndef KEYBOARD_HH
#define KEYBOARD_HH

#include "KeyboardSettings.hh"
#include "KeyboardInfo.hh"
#include "BooleanInput.hh"
#include "MSXEventListener.hh"
#include "StateChangeListener.hh"

#include "EmuDuration.hh"
#include "Event.hh"
#include "EventListener.hh"
#include "RecordedCommand.hh"
#include "Schedulable.hh"
#include "SimpleDebuggable.hh"
#include "StringSetting.hh"
#include "serialize_meta.hh"

#include <array>
#include <cstdint>
#include <deque>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <imm.h>
#endif // _WIN32

namespace openmsx {

class MSXMotherBoard;
class Scheduler;
class CommandController;
class DeviceConfig;
class EventDistributor;
class MSXEventDistributor;
class StateChangeDistributor;
class TclObject;
class Interpreter;
class JoystickManager;

struct KeyCodeMsxMapping {
	SDL_Keycode hostKeyCode;
	KeyMatrixPosition msx;
};
struct ScanCodeMsxMapping {
	SDL_Scancode hostScanCode;
	KeyMatrixPosition msx;
};

class Keyboard final : private MSXEventListener, private StateChangeListener
                     , private Schedulable, private EventListener
{
public:
	static constexpr int MAX_KEYSYM = 0x150;
	enum class Matrix : uint8_t { MSX, SVI, CVJOY, SEGA, NUM };

	/** Constructs a new Keyboard object.
	 * @param motherBoard ref to the motherBoard
	 * @param scheduler ref to the scheduler
	 * @param commandController ref to the command controller
	 * @param eventDistributor ref to the emu event distributor
	 * @param msxEventDistributor ref to the user input event distributor
	 * @param stateChangeDistributor ref to the state change distributor
	 * @param matrix which system's keyboard matrix to use
	 * @param config ref to the device configuration
	 */
	Keyboard(MSXMotherBoard& motherBoard, Scheduler& scheduler,
	         CommandController& commandController,
	         EventDistributor& eventDistributor,
	         MSXEventDistributor& msxEventDistributor,
	         StateChangeDistributor& stateChangeDistributor,
	         Matrix matrix, const DeviceConfig& config);

	~Keyboard();

	[[nodiscard]] const MsxChar2Unicode& getMsxChar2Unicode() const;

	/** Returns a pointer to the current KeyBoard matrix
	 */
	[[nodiscard]] std::span<const uint8_t, KeyMatrixPosition::NUM_ROWS> getKeys() const;

	[[nodiscard]] Matrix getMatrix() const { return matrixType; }
	/** Does the MSX have a numeric keypad? */
	[[nodiscard]] bool hasKeypad() const {
		// (the keyboard_info file of a keyboard with a numeric keypad
		// has all its keys, NUMPAD_0 etc.)
		return keyboardInfo.getMsxKeyPosition(MsxKeyName::NUMPAD_0).isValid();
	}
	[[nodiscard]] const KeyboardInfo& getKeyboardInfo() const { return keyboardInfo; }
	/** Mask (see UnicodeKeymap::KeyInfo) with the active modifiers: those of
	  * which the key is pressed, or for lock keys (e.g. KANA on Japanese
	  * machines) those of which the lock is on.
	  */
	[[nodiscard]] uint8_t getActiveModifiers() const;
	/** The kbd_key_mapping_<family> setting, or nullptr for a machine
	  * without a keyboard.
	  */
	[[nodiscard]] StringSetting* getKeyMappingSetting() {
		return keyMappingSetting ? &*keyMappingSetting : nullptr;
	}
	/** The kbd_key_mapping_set_<family> setting (the loaded mapping set),
	  * or nullptr for a machine without a keyboard.
	  */
	[[nodiscard]] StringSetting* getKeyMappingSetSetting() {
		return keyMappingSetSetting ? &*keyMappingSetSetting : nullptr;
	}
	/** The host inputs of the loaded mapping set for this key name, if the
	  * set has an entry for it: then that entry replaces the one of the
	  * family mapping (an empty list switches the key off).
	  */
	[[nodiscard]] std::optional<TclObject> getMappingSetEntry(std::string_view name) const;
	/** The matrix position of a key in the key mapping: a key name of this
	  * MSX, or MATRIX_<row>_<bit>. An invalid position for a key that this
	  * MSX doesn't have.
	  */
	[[nodiscard]] KeyMatrixPosition getMappedKeyPosition(std::string_view name) const;
	/** The name of a matrix position in the key mapping:
	  * MATRIX_<row>_<bit>. */
	[[nodiscard]] static std::string matrixKeyName(KeyMatrixPosition pos);
	/** How the key at 'pos' is pressed besides the key mapping, by the
	  * built-in handling of the letters, digits, symbols and space in the current
	  * mapping mode: in CHARACTER mode by typing a character that it types
	  * ('viaTyping'), in KEY and POSITIONAL mode by these host keys (in the
	  * syntax of the key mapping, e.g. "keyb Q"; host keys that are used in
	  * the key mapping are left out, they only do what the mapping says).
	  */
	struct AutomaticInput {
		bool viaTyping = false;
		std::vector<std::string> hostKeys;

		[[nodiscard]] bool empty() const { return !viaTyping && hostKeys.empty(); }
	};
	[[nodiscard]] AutomaticInput getAutomaticInput(KeyMatrixPosition pos) const;

	void transferHostKeyMatrix(const Keyboard& source);
	void setFocus(bool newFocus, EmuTime time);

	template<typename Archive>
	void serialize(Archive& ar, unsigned version);

private:
	// MSXEventListener
	void signalMSXEvent(const Event& event,
	                    EmuTime time) noexcept override;
	// StateChangeListener
	void signalStateChange(const StateChange& event) override;
	void stopReplay(EmuTime time) noexcept override;

	// Schedulable
	void executeUntil(EmuTime time) override;

	// EventListener
	bool signalEvent(const Event& event) override;

	void syncHostKeyMatrix(EmuTime time);
	/** Returns true iff the given key is currently held down in the MSX
	  * keyboard matrix. Pressing such a key again does not produce a new
	  * key-press edge, so the MSX will not see it as a new key press.
	  */
	[[nodiscard]] bool isKeyMatrixPressed(KeyMatrixPosition pos) const;
	void pressKeyMatrixEvent(EmuTime time, KeyMatrixPosition pos);
	void releaseKeyMatrixEvent(EmuTime time, KeyMatrixPosition pos);
	void changeKeyMatrixEvent (EmuTime time, uint8_t row, uint8_t newValue);

	void checkKeyMapping(TclObject& value) const;
	void parseKeyMapping(const TclObject& familyMapping, const TclObject& set);
	[[nodiscard]] static std::optional<KeyMatrixPosition> parseMatrixKeyName(std::string_view name);
	bool processKeyMapping(const Event& event, EmuTime time);
	void setMappedInput(EmuTime time, KeyMatrixPosition pos, bool active);
	void pressMappedKey(EmuTime time, KeyMatrixPosition pos, bool down);
	void releaseMappedKeys(EmuTime time);
	[[nodiscard]] std::pair<unsigned, UnicodeKeymap::KeyInfo> getCharacter(const KeyEvent& keyEvent) const;
	/** The MSX key that a host key presses in POSITIONAL mode (or an
	  * invalid position: none).
	  */
	[[nodiscard]] KeyMatrixPosition getPositionalKey(SDL_Keycode keyCode, SDL_Scancode scanCode) const;
	void processSdlKey(EmuTime time, SDLKey key);
	bool processQueuedEvent(const Event& event, EmuTime time);
	bool processKeyEvent(EmuTime time, bool down, const KeyEvent& keyEvent);
	void updateKeyMatrix(EmuTime time, bool down, KeyMatrixPosition pos);
	void processCmd(Interpreter& interp, std::span<const TclObject> tokens, bool up);
	[[nodiscard]] uint8_t getNeededModifiers(
		UnicodeKeymap::KeyInfo keyInfo, unsigned unicode) const;
	bool pressUnicodeByUser(
			EmuTime time, UnicodeKeymap::KeyInfo keyInfo, unsigned unicode,
			bool down);
	uint8_t pressAscii(unsigned unicode, bool down, bool mayToggleLocks = true);
	void pressLockKeys(uint8_t lockKeysMask, bool down);
	[[nodiscard]] bool commonKeys(unsigned unicode1, unsigned unicode2) const;
	void debug(const char* format, ...) const;

	/** Bit vector (using KeyInfo::Modifier's numbering) of the modifiers
	  * that currently behave as lock keys: those that are lock keys on this
	  * machine (see modifierIsLock), except the ones of which the BIOS keeps
	  * the lock while it doesn't seem to do so now (see BiosLockCheck).
	  */
	[[nodiscard]] uint8_t getLockMods() const;
	/** Bit vector of the lock keys that are currently on in the emulated
	  * machine: from locksOn, or from the BIOS for the locks it keeps
	  * itself. Only meaningful for the bits in getLockMods().
	  */
	[[nodiscard]] uint8_t getLocksOn() const;
	/** Bit vector of the modifiers of which only the BIOS keeps the lock
	  * state (see biosLockChecks), so they're not counted in locksOn.
	  */
	[[nodiscard]] uint8_t getBiosLockMask() const;
	/** Returns a bit vector in which the bit for a modifier is set iff that
	  * modifier is a lock key and must be toggled before the given key input
	  * can be produced.
	  */
	uint8_t needsLockToggle(const UnicodeKeymap::KeyInfo& keyInfo) const;

private:
	CommandController& commandController;
	MSXEventDistributor& msxEventDistributor;
	StateChangeDistributor& stateChangeDistributor;
	EventDistributor& eventDistributor;
	JoystickManager& joystickManager;

	// The host keys of the character keys by keycode (KEY mode, and CHARACTER
	// mode for keys that don't type a character, e.g. CTRL+letter): the keys
	// of this MSX with the same character, or else their position on an
	// international keyboard of the family (see adaptToKeymap()).
	std::vector<KeyCodeMsxMapping> keyCodeTab;
	std::span<const ScanCodeMsxMapping> scanCodeTab;

	// the positions of the modifier keys (from the keyboard_info file)
	array_with_enum_index<UnicodeKeymap::KeyInfo::Modifier, KeyMatrixPosition> modifierPos;

	struct KeyMatrixUpCmd final : RecordedCommand {
		KeyMatrixUpCmd(CommandController& commandController,
			       StateChangeDistributor& stateChangeDistributor,
			       Scheduler& scheduler);
		void execute(std::span<const TclObject> tokens, TclObject& result,
			     EmuTime time) override;
		[[nodiscard]] std::string help(std::span<const TclObject> tokens) const override;
	} keyMatrixUpCmd;

	struct KeyMatrixDownCmd final : RecordedCommand {
		KeyMatrixDownCmd(CommandController& commandController,
				 StateChangeDistributor& stateChangeDistributor,
				 Scheduler& scheduler);
		void execute(std::span<const TclObject> tokens, TclObject& result,
			     EmuTime time) override;
		[[nodiscard]] std::string help(std::span<const TclObject> tokens) const override;
	} keyMatrixDownCmd;

	struct KeyPositionCmd final : Command {
		KeyPositionCmd(CommandController& commandController);
		void execute(std::span<const TclObject> tokens, TclObject& result) override;
		[[nodiscard]] std::string help(std::span<const TclObject> tokens) const override;
		void tabCompletion(std::vector<std::string>& tokens) const override;
	} keyPositionCmd;

	class KeyInserter final : public RecordedCommand, public Schedulable {
	public:
		KeyInserter(CommandController& commandController,
			    StateChangeDistributor& stateChangeDistributor,
			    Scheduler& scheduler);
		[[nodiscard]] bool isActive() const { return isPending().has_value(); }
		template<typename Archive>
		void serialize(Archive& ar, unsigned version);

	private:
		void type(std::string_view str);
		void reschedule(EmuTime time);
		void rescheduleAfterLockPress(EmuTime time);

		// Command
		void execute(std::span<const TclObject> tokens, TclObject& result,
			     EmuTime time) override;
		[[nodiscard]] std::string help(std::span<const TclObject> tokens) const override;
		void tabCompletion(std::vector<std::string>& tokens) const override;

		// Schedulable
		void executeUntil(EmuTime time) override;

	private:
		std::string text_utf8;
		unsigned last = 0;
		uint8_t lockKeysMask = 0;
		bool releaseLast = false;
		uint8_t oldLocksOn = 0;

		bool releaseBeforePress = false;
		int typingFrequency = 15;
	} keyTypeCmd;

	struct Msxcode2UnicodeCmd final : public Command {
		explicit Msxcode2UnicodeCmd(CommandController& commandController);
		void execute(std::span<const TclObject> tokens, TclObject& result) override;
		[[nodiscard]] std::string help(std::span<const TclObject> tokens) const override;
	} msxcode2UnicodeCmd;

	struct Unicode2MsxcodeCmd final : public Command {
		explicit Unicode2MsxcodeCmd(CommandController& commandController);
		void execute(std::span<const TclObject> tokens, TclObject& result) override;
		[[nodiscard]] std::string help(std::span<const TclObject> tokens) const override;
	} unicode2MsxcodeCmd;

	class CapsLockAligner final : private EventListener, private Schedulable {
	public:
		CapsLockAligner(EventDistributor& eventDistributor,
				Scheduler& scheduler);
		~CapsLockAligner();

		/** Align the CAPS lock of the MSX with the one of the host at
		  * the given time (unless it's already busy aligning). */
		void alignAt(EmuTime time);

	private:
		// EventListener
		bool signalEvent(const Event& event) override;

		// Schedulable
		void executeUntil(EmuTime time) override;

		void alignCapsLock(EmuTime time);

	private:
		EventDistributor& eventDistributor;

		enum CapsLockAlignerStateType : uint8_t {
			MUST_ALIGN_CAPSLOCK, MUST_DISTRIBUTE_KEY_RELEASE, IDLE
		} state = IDLE;
	} capsLockAligner;

#if defined(_WIN32)
	class ImeManager final : private EventListener {
	public:
		ImeManager(EventDistributor& eventDistributor);
		~ImeManager();

	private:
		// EventListener
		bool signalEvent(const Event& event) override;

	private:
		EventDistributor& eventDistributor;

		HIMC hImc;

	} imeManager;
#endif

	KeyboardSettings keyboardSettings;

	/** The mapping of host inputs to the MSX keys that have the same name
	  * on all keyboards of this computer family (the
	  * kbd_key_mapping_<family> setting). Not for a machine without a
	  * keyboard. */
	std::optional<StringSetting> keyMappingSetting;
	/** The loaded mapping set (kbd_key_mapping_set_<family>): entries that
	  * replace the ones in keyMappingSetting for the same keys. */
	std::optional<StringSetting> keyMappingSetSetting;
	struct KeyMapping {
		struct Input {
			BooleanInput input;
			bool active = false;
		};
		std::string machineKeyName;
		KeyMatrixPosition key;
		std::vector<Input> inputs;
	};
	/** The entries of the setting for the keys that this MSX has. */
	std::vector<KeyMapping> keyMappings;
	/** Per matrix position: the number of active inputs of the key mapping
	  * for that key (it's pressed while this isn't 0). */
	std::array<std::array<unsigned, KeyMatrixPosition::NUM_COLS>, KeyMatrixPosition::NUM_ROWS> mappedInputCount = {};

	class MsxKeyEventQueue final : public Schedulable {
	public:
		MsxKeyEventQueue(Scheduler& scheduler, Interpreter& interp);
		void process_asap(EmuTime time,
		                  const Event& event);
		void clear();
		template<typename Archive>
		void serialize(Archive& ar, unsigned version);
	private:
		// Schedulable
		void executeUntil(EmuTime time) override;

		void processFront(EmuTime time, bool late);
	private:
		std::deque<Event> eventQueue;
		Interpreter& interp;
	} msxKeyEventQueue;

	/** Checks whether the BIOS keeps the lock of a modifier: on each press
	  * of that key in the matrix by the user, it checks a bit later whether
	  * the lock state in the BIOS changed (in time for the BIOS to have
	  * handled the press, but before it repeats a held key). Software that
	  * doesn't use the BIOS keyboard routine (e.g. MIDAS, or built-in
	  * firmware) has no such lock.
	  * Only used to help CHARACTER mode and 'type', so it's not part of a
	  * savestate: after loading one, it starts again from 'the BIOS keeps
	  * it' (as at power on) and checks the next press.
	  */
	class BiosLockCheck final : public Schedulable {
	public:
		/** @param name_ Name of the lock, for kbd_trace_key_presses.
		  * @param countAsFallback_ When the BIOS doesn't seem to keep the
		  *                 lock, use the count in locksOn instead of not
		  *                 toggling it at all (for CAPS, which also has
		  *                 to follow the Caps Lock of the host).
		  */
		BiosLockCheck(Scheduler& scheduler_, Keyboard& keyboard_,
		              Matrix matrix, UnicodeKeymap::KeyInfo::Modifier modifier_,
		              const char* name_, bool countAsFallback_ = false);
		/** Is there a BIOS variable for this lock on this machine? */
		[[nodiscard]] bool isActive() const { return address != 0; }
		[[nodiscard]] bool countsAsFallback() const { return countAsFallback; }
		void keyPress(EmuTime time);
		void keyRelease(EmuTime time);
		[[nodiscard]] UnicodeKeymap::KeyInfo::Modifier getModifier() const { return modifier; }
		[[nodiscard]] uint8_t getMask() const {
			return uint8_t(1 << std::to_underlying(modifier));
		}
		[[nodiscard]] bool biosKeepsLock() const { return keepsLock; }
		/** Is the lock on, according to the BIOS? */
		[[nodiscard]] bool isLockOn(EmuTime time) const;
	private:
		[[nodiscard]] uint8_t readVariable(EmuTime time) const;

		// Schedulable
		void executeUntil(EmuTime time) override;

		Keyboard& keyboard;
		const UnicodeKeymap::KeyInfo::Modifier modifier;
		const uint16_t address; // of the BIOS variable, 0 if there's none
		const uint8_t lockBit; // bit(s) of this lock in that variable
		const uint8_t changeMask; // bits that a press of the key may change
		const char* const name;
		const bool countAsFallback;
		EmuTime pressTime = EmuTime::zero();
		bool keepsLock = true;
		uint8_t variableBefore = 0;
		mutable std::optional<uint8_t> lastValue; // see readVariable()
		bool shortPress = false;
	};
	/** How long 'type' must at least keep a lock key pressed, zero if
	  * there's no minimum (see getTypeLockHold()).
	  */
	const EmuDuration typeLockHold;
	/** One for each lock that the BIOS keeps itself (only used when that
	  * modifier is a lock key on this machine, see modifierIsLock).
	  */
	std::array<BiosLockCheck, 3> biosLockChecks;

	struct KeybDebuggable final : SimpleDebuggable {
		explicit KeybDebuggable(MSXMotherBoard& motherBoard);
		[[nodiscard]] uint8_t read(unsigned address) override;
		void write(unsigned address, uint8_t value) override;
		void readBlock(unsigned start, std::span<uint8_t> output) override;
	} keybDebuggable;

	KeyboardInfo keyboardInfo;
	const Matrix matrixType;

	// Remembers the last unicode for a key-press-scancode. To be used later
	// on the corresponding key-release, because those don't have unicode info.
	// Since there are keys for which keycodes are not reported, it is not
	// desirable to save them as keycodes.
	// To be able to serialize this, we use int32_t instead of
	// SDL_Scancode, because enums are not serializable
	std::vector<std::pair<int32_t, uint32_t>> lastUnicodeForScancode; // sorted on SDL_Scancode
	static_assert(sizeof(int32_t) >= sizeof(SDL_Scancode), "lastUnicodeForScancode: 1st elm. size error.");

	/** Keyboard matrix state for 'keymatrix' command. */
	std::array<uint8_t, KeyMatrixPosition::NUM_ROWS> cmdKeyMatrix;
	/** Keyboard matrix state for 'type' command. */
	std::array<uint8_t, KeyMatrixPosition::NUM_ROWS> typeKeyMatrix;
	/** Keyboard matrix state for pressed user keys (live or replay). */
	std::array<uint8_t, KeyMatrixPosition::NUM_ROWS> userKeyMatrix;
	/** Keyboard matrix state that is always in sync with host keyb, also during replay. */
	std::array<uint8_t, KeyMatrixPosition::NUM_ROWS> hostKeyMatrix;
	/** Combination of 'cmdKeyMatrix', 'typeKeyMatrix' and 'userKeyMatrix'. */
	mutable std::array<uint8_t, KeyMatrixPosition::NUM_ROWS> keyMatrix;

	uint8_t msxModifiers = 0xff;

	/** For each host key that is still held and typed a character (in
	  * pressUnicodeByUser(), CHARACTER mode only): which character it
	  * typed, how that was typed in the MSX, and whether that MSX key is
	  * still pressed.
	  */
	struct CharInfoOfHeldHostKey {
		/** The typed character, to find the entry back when the host key
		  * is released. */
		unsigned unicode;
		/** The MSX key that was pressed for it. Stored, because it must be
		  * released when another key is pressed, and then only the KeyInfo
		  * of the character of that other key is known. */
		KeyMatrixPosition pos;
		/** The non-lock modifiers that the character needs: compared with
		  * the ones of a newly pressed key, and kept pressed while the host
		  * key is held. They follow from the character's mapping,
		  * except SHIFT for a-z and A-Z, which is as the user held it when
		  * the key was pressed (see getNeededModifiers()). That may have
		  * changed since, so the set is stored rather than recomputed. */
		uint8_t neededModifiers;
		/** True iff its MSX key has already been released while the host
		  * key is still held (because a key was pressed after it whose
		  * character needs other modifiers). */
		bool releasedInMsx;
	};
	std::vector<CharInfoOfHeldHostKey> charInfoOfHeldHostKeys;

	/** True iff pressing multiple keys at once can add ghost key presses. */
	const bool keyGhosting;
	/** True iff Shift, Graph and Code are protected against key ghosting. */
	const bool keyGhostingSGCprotected;
	/** Bit vector where each modifier's bit (using KeyInfo::Modifier's
	  * numbering) is set iff it is a lock key.
	  */
	const uint8_t modifierIsLock;
	mutable bool keysChanged = false;
	/** Bit vector where each modifier's bit (using KeyInfo::Modifier's
	  * numbering) is set iff it is a lock key that is currently on in
	  * the emulated machine. Not for the locks that the BIOS keeps
	  * itself, see getBiosLockMask().
	  */
	uint8_t locksOn = 0;
	/** How many times 'type' pressed lock keys for the current character
	  * (or to restore the locks at the end). It gives up after a few times,
	  * e.g. when the running software doesn't handle the lock keys as
	  * expected. Not part of a savestate (after loading one, 'type' may
	  * just try a few times more).
	  */
	uint8_t typeLockTries = 0;

	/*  Countermeasure for missing Release events on Japanese keyboard s*/
	enum class HostKeyMap : uint8_t { UNKNOWN, EN, JP };
	HostKeyMap hostKeyMap = HostKeyMap::UNKNOWN;

	bool focus = true;
};
SERIALIZE_CLASS_VERSION(Keyboard, 5);

} // namespace openmsx

#endif
