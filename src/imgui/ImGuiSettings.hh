#ifndef IMGUI_SETTINGS_HH
#define IMGUI_SETTINGS_HH

#include "AnalogInput.hh"
#include "FileListWidget.hh"
#include "ImGuiPart.hh"
#include "ImGuiUtils.hh"
#include "freetype_utils.hh"

#include "Shortcuts.hh"

#include "EventListener.hh"

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace openmsx {

class JoystickManager;
class Keyboard;
class StringSetting;

class ImGuiSettings final : public ImGuiPart, private EventListener
{
public:
	explicit ImGuiSettings(ImGuiManager& manager);
	~ImGuiSettings();

	[[nodiscard]] zstring_view iniName() const override { return "settings"; }
	void save(ImGuiTextBuffer& buf) override;
	void loadLine(std::string_view name, zstring_view value) override;
	void loadEnd() override;

	void showMenu(MSXMotherBoard* motherBoard) override;
	void paint(MSXMotherBoard* motherBoard) override;

private:
	bool signalEvent(const Event& event) override;
	void initListener();
	void deinitListener();
	void deinitListenerIfIdle();

	void setStyle() const;
	void paintJoystick(MSXMotherBoard& motherBoard, JoystickManager& joystickManager);
	void paintKeyboardMapping(MSXMotherBoard& motherBoard, const JoystickManager& joystickManager);
	/** The name of the loaded keyboard mapping set (empty if none). */
	[[nodiscard]] std::string getLoadedKeyMappingSet();
	[[nodiscard]] bool isEditingKeyMappingSet(std::string_view loadedSet) const {
		return !loadedSet.empty() && (editedKeyMappingSet == loadedSet);
	}
	/** The setting that the keyboard mapping window edits: the loaded
	  * mapping set, or the family mapping. */
	[[nodiscard]] StringSetting* getEditedKeyMapping(Keyboard& keyboard, std::string_view loadedSet) const;
	void paintCalibrate(JoystickManager& joystickManager);
	void paintFont();
	void paintShortcut();
	void paintEditShortcut();

	struct FontInfo {
		std::string filename;
		std::string displayName;
		int faceIndex = 0;
	};
	std::span<const FontInfo> getAvailableFonts();

private:
	bool showConfigureJoystick = false;
	bool showConfigureKeyboard = false;
	bool showFont = false;
	bool showShortcut = false;
	Shortcuts::ID editShortcutId = Shortcuts::ID::INVALID;

	unsigned joystick = 0;
	unsigned addPopupForKey = unsigned(-1);
	unsigned removePopupForKey = unsigned(-1);
	float popupTimeout = 0.0f;
	// keyboard mapping: the key for which a host input is being captured
	// (empty when none), the one of the 'Remove' popup, and the position in
	// the 'Matrix position' popup
	std::string addPopupForMachineKey;
	std::string removePopupForMachineKey;
	int matrixRow = 0;
	int matrixBit = 0;
	// the mapping set that is edited instead of the family mapping (only
	// while it's loaded), and the name in the 'New mapping set' popup
	std::string editedKeyMappingSet;
	// keyboard mapping window: hide the keys that are only pressed automatically
	bool hideAutomaticMappings = false;
	std::string newSetName;
	bool listening = false;

	im::WindowStatus calibrateWindow;

	struct AnalogStatus {
		AnalogInput binding;
		float value = 0.0f;
	};
	std::vector<AnalogStatus> analogBindings;

	int selectedStyle = -1; // no style loaded yet
	unsigned selectedJoystick = 0; // calibrate joystick
	std::string saveLayoutName;

	FileListWidget saveLayout;
	FileListWidget loadLayout;
	FileListWidget keyMappingSetList;
	ConfirmDialog confirmOverwrite;

	std::vector<FontInfo> availableFonts;

	static constexpr auto persistentElements = std::tuple{
		PersistentElement{"style", &ImGuiSettings::selectedStyle},
	};
};

} // namespace openmsx

#endif
