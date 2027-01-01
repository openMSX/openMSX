// SPDX-License-Identifier: GPL-2.0-or-later
#include "ImGuiMachine.hh"

#include "CustomFont.h"
#include "ImGuiConnector.hh"
#include "ImGuiCpp.hh"
#include "ImGuiManager.hh"
#include "ImGuiMedia.hh"
#include "ImGuiUtils.hh"

#include "BooleanSetting.hh"
#include "CartridgeSlotManager.hh"
#include "Debuggable.hh"
#include "Debugger.hh"
#include "FileException.hh"
#include "FileOperations.hh"
#include "GlobalSettings.hh"
#include "HardwareConfig.hh"
#include "MSXCliComm.hh"
#include "MSXCommandController.hh"
#include "MSXMotherBoard.hh"
#include "Reactor.hh"
#include "RealDrive.hh"
#include "RomInfo.hh"
#include "VDP.hh"
#include "VDPVRAM.hh"

#include "enumerate.hh"
#include "narrow.hh"

#include <imgui.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <memory>

using namespace std::literals;

constexpr static std::string_view EMPTY = "(empty)";

namespace openmsx {

static constexpr array_with_enum_index<SetupDepth, zstring_view> depthNodeNames = {
	"None",
	"Machine",
	"Extensions",
	"Connectors",
	"Media",
	"Run time state"
};


ImGuiMachine::ImGuiMachine(ImGuiManager& manager_)
	: ImGuiPart(manager_)
	, setupFileList("setup", Reactor::SETUP_EXTENSION, Reactor::SETUP_DIR)
	, confirmDialog("Confirm##setup")
{

	setupFileList.drawAction = [&] {
		im::Group([&]{
			setupFileList.drawTable();
			im::Disabled(previewSetup.fullName.empty(), [&] {
				if (ImGui::Button("Load")) {
					manager.executeDelayed([this] {
						try {
							auto& reactor = manager.getReactor();
							reactor.switchMachineFromSetup(previewSetup.fullName);
						} catch (MSXException& e) {
							// this will be very rare, don't bother showing the error
							previewSetup.lastExceptionMessage = e.getMessage();
						}
					});
				}
			});
		});
		ImGui::SameLine();
		im::Group([&]{
			if (previewSetup.motherBoard) {
				showSetupOverviewView(*previewSetup.motherBoard);
			} else {
				showNonExistingPreview();
			}
		});
	};

	setupFileList.displayColor = [&](const FileListWidget::Entry& entry) {
		return !previewSetup.lastExceptionMessage.empty() && previewSetup.fullName == entry.fullName ? imColor::ERROR : imColor::TEXT;
	};

	setupFileList.singleClickAction = [&](const FileListWidget::Entry& entry) {
		if (previewSetup.fullName == entry.fullName) return;

		// record entry names, but (so far) without loaded motherboard
		// this prevents that when loading failed, we don't continue retrying
		previewSetup.fullName = entry.fullName;
		previewSetup.name = entry.getDefaultDisplayName();
		// but we shouldn't reset the motherBoard yet during painting...

		loadPreviewSetup();
	};

	setupFileList.doubleClickAction = [&](const FileListWidget::Entry& entry) {
		// only execute if there was no error when previewing this entry (if we did)
		if (entry.fullName == previewSetup.fullName && !previewSetup.lastExceptionMessage.empty()) return;
		manager.executeDelayed([&entry = entry, &manager = manager] {
			try {
				manager.getReactor().switchMachineFromSetup(entry.fullName);
			} catch (MSXException&) {
				// this will be very rare, don't bother showing the error
			}

		});
	};

	setupFileList.displayName = [&](const FileListWidget::Entry& entry) {
		auto defaultDisplayName = entry.getDefaultDisplayName();
		bool isDefault = manager.getReactor().getDefaultSetupSetting().getString() == defaultDisplayName;
		return strCat(defaultDisplayName, strCat_if(isDefault, " [default]"sv));
	};

	setupFileList.deleteAction = [&](const FileListWidget::Entry& entry) {
		setupFileList.defaultDeleteAction(entry);
		auto& defaultSetting = manager.getReactor().getDefaultSetupSetting();
		if (defaultSetting.getString() == previewSetup.name) {
			// user just deleted the default. Let's clear it then as well, to avoid an error next startup.
			defaultSetting.setString("");
		}
	};
}

void ImGuiMachine::save(ImGuiTextBuffer& buf)
{
	savePersistent(buf, *this, persistentElements);
	for (const auto& item : recentMachines) {
		buf.appendf("machine.recent=%s\n", item.c_str());
	}
}

void ImGuiMachine::loadLine(std::string_view name, zstring_view value)
{
	if (loadOnePersistent(name, value, *this, persistentElements)) {
		// already handled
	} else if (name == "machine.recent") {
		recentMachines.push_back(value);
	}
}

void ImGuiMachine::showMenu(MSXMotherBoard* motherBoard)
{
	bool loadSetupOpen = false;
	im::Menu("Machine", [&]{
		using enum SetupDepth;

		auto& reactor = manager.getReactor();
		const auto& hotKey = reactor.getHotKey();

		ImGui::MenuItem("Select MSX machine...", nullptr, &selectMachineWindow.open);
		showRecentMachinesMenu();

		auto showSetupDepthLevelSelector = [&](const std::string& displayText, const bool includeNone, SetupDepth currentDepth) {
			static constexpr array_with_enum_index<SetupDepth, zstring_view> helpText = {
				"Do not save.",
				"Only the machine itself, without anything in it.",
				"The machine with all plugged in extensions.",
				"The machine, with all plugged in extensions and all things that are plugged into the connectors.",
				"The machine, with all plugged in extensions and all things that are plugged into the connectors and also all inserted media.",
				"The full state of the machine, with everything that's in it at the current time."
			};

			auto depthNodeNameForCombo = [&](SetupDepth depth) {
				return tmpStrCat(strCat_if(depth != one_of(NONE, MACHINE), "+ "sv), depthNodeNames[depth]);
			};

			SetupDepth selectedDepth = currentDepth;
			im::Combo(displayText.c_str(), depthNodeNameForCombo(currentDepth).c_str(), [&]{
				const auto indent = ImGui::CalcTextSize("m").x;
				for (auto d_ : xrange(std::to_underlying(includeNone ? NONE : MACHINE), std::to_underlying(NUM))) {
					const auto d = static_cast<SetupDepth>(d_);
					if (d != one_of(NONE, MACHINE)) {
						ImGui::Indent(indent);
					}
					if (ImGui::Selectable(depthNodeNameForCombo(d).c_str())) {
						selectedDepth = d;
					}
					simpleToolTip(helpText[d]);
				}
			});
			HelpMarker("Select the depth level of what to include in the setup that will be saved. "
				"All levels above the one you selected will also be included.");
			return selectedDepth;
		};

		if (motherBoard) {
			ImGui::Separator();

			ImGui::MenuItem("Quick setup editor", nullptr, &showQuickSetupEditor);

			loadSetupOpen = setupFileList.menu("Load setup");

			saveSetupOpen = im::Menu("Save setup", true, [&]{
				ImGui::TextUnformatted("Save current setup:");

				saveSetupDepth = showSetupDepthLevelSelector("Select depth level", false, saveSetupDepth);

				auto exists = [&]{
					auto filename = FileOperations::parseCommandFileArgument(
						saveSetupName, Reactor::SETUP_DIR, "", Reactor::SETUP_EXTENSION);
					return FileOperations::exists(filename);
				};
				if (!saveSetupOpen) {
					// on each re-open of this menu, create a suggestion for a name
					auto configName = motherBoard->getMachineName();
					const auto* info = findMachineInfo(configName);
					// The display name is free-form text, it can contain
					// characters that are invalid in a filename, e.g.
					// "Philips VG 8235/39".
					auto initialSaveSetupName = FileOperations::cleanFilename(
						info ? info->displayName : configName);
					saveSetupName = initialSaveSetupName;
					if (exists()) {
						saveSetupName = FileOperations::stem(FileOperations::getNextNumberedFileName(
							Reactor::SETUP_DIR, initialSaveSetupName, Reactor::SETUP_EXTENSION, true));
					}
				}
				ImGui::InputText("##save-setup-name", &saveSetupName);
				simpleToolTip(saveSetupName);
				ImGui::SameLine();
				if (ImGui::Button("Save")) {
					ImGui::CloseCurrentPopup();

					auto action = [this, motherBoard] {
						if (motherBoard) {
							try {
								// pass full filename
								auto filename = FileOperations::parseCommandFileArgument(
									saveSetupName, Reactor::SETUP_DIR, "", Reactor::SETUP_EXTENSION);
								motherBoard->storeAsSetup(filename, saveSetupDepth);
								manager.getCliComm().printInfo(strCat("Setup saved to ", filename));
								if (setSetupAsDefault) {
									manager.getReactor().getDefaultSetupSetting().setString(saveSetupName);
								}
							} catch (MSXException& e) {
								manager.getCliComm().printError(
									"Couldn't save setup: ", e.getMessage());
							}
							setSetupAsDefault = false;
						}
					};
					auto delayedAction = [manager = &manager, action] {
						manager->executeDelayed(action);
					};
					if (exists()) {
						confirmDialog.open(
							strCat("Overwrite setup with name '", saveSetupName, "'?"),
							delayedAction);
					} else {
						delayedAction();
					}
				}
				ImGui::Checkbox("Set as default", &setSetupAsDefault);
				simpleToolTip("Check this to set the setup you are saving as default setup: load this setup when starting up openMSX if no other setup is specified.");
				ImGui::Separator();
				showSetupOverviewSave(*motherBoard);
			});

			im::Menu("Current setup", true, [&]{
				showSetupOverviewView(*motherBoard);
			});
		}

		setupSettingsOpen = im::Menu("Setup settings", true, [&]{
			auto currentSaveAtExitName = manager.getReactor().getSaveSetupAtExitNameSetting().getString();
			auto& defaultSetupSetting = reactor.getDefaultSetupSetting();
			bool startMachine = defaultSetupSetting.getString().empty();
			if (!setupSettingsOpen) {
				setups = Reactor::getSetups();
				// make sure previousDefaultSetup is initialized properly
				if (defaultSetupSetting.getString().empty()) {
					previousDefaultSetup = setups.empty() ? currentSaveAtExitName : setups.front();
				} else {
					previousDefaultSetup = defaultSetupSetting.getString();
				}
			}
			ImGui::TextUnformatted("When openMSX starts:");
			if (ImGui::RadioButton("Load a machine", startMachine)) {
				previousDefaultSetup = defaultSetupSetting.getValue().getString();
				defaultSetupSetting.setValue(TclObject());
			}
			HelpMarker("Select this option to load the specified machine when openMSX starts up, instead of a setup.");
			im::DisabledIndent(!startMachine, [&] {
				auto& allMachines = getAllMachines();
				auto currentDefault = reactor.getDefaultMachineSetting().getString();
				auto currentDefaultDisplay = [&] {
					if (const auto* info = findMachineInfo(currentDefault)) {
						return info->displayName;
					}
					return std::string(currentDefault);
				}();
				im::Combo("##defaultMachine", currentDefaultDisplay.c_str(), [&]{
					for (auto& info: allMachines) {
						bool ok = getTestResult(info).empty();
						im::StyleColor(!ok, ImGuiCol_Text, getColor(imColor::ERROR), [&]{
							if (ImGui::Selectable(info.displayName.c_str())) {
								reactor.getDefaultMachineSetting().setValue(TclObject(info.configName));
								// clear the default setup setting to avoid loading that at startup
								defaultSetupSetting.setValue(TclObject());
							}
							if (info.configName == currentDefault && ImGui::IsWindowAppearing()) ImGui::SetScrollHereY();
							if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_NoSharedDelay | ImGuiHoveredFlags_Stationary)) {
								im::ItemTooltip([&]{
									printConfigInfo(info);
								});
							}
						});
					}
				});
			});
			if (ImGui::RadioButton("Load a setup", !startMachine)) {
				defaultSetupSetting.setValue(TclObject(previousDefaultSetup));
			}

			HelpMarker("Select this option to load the specified setup when openMSX starts up. "
				"Note that in case the setup cannot be loaded, the machine shown at the other "
				"option will be loaded after all.");
			im::DisabledIndent(startMachine, [&] {
				auto currentDefault = startMachine ? previousDefaultSetup : defaultSetupSetting.getString();
				auto showSetup = [&](zstring_view setup) {
					if (ImGui::Selectable(setup.c_str())) {
						defaultSetupSetting.setValue(TclObject(setup));
					}
					if (setup == currentDefault && ImGui::IsWindowAppearing()) ImGui::SetScrollHereY();
					if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_NoSharedDelay | ImGuiHoveredFlags_Stationary)) {
						if (previewSetup.name != setup) {
							try {
								previewSetup.fullName = userDataFileContext(Reactor::SETUP_DIR).resolve(tmpStrCat(setup, Reactor::SETUP_EXTENSION));
								loadPreviewSetup();
							} catch (FileException&) {
								manager.executeDelayed([this] {
									previewSetup.motherBoard.reset();
								});
							}
						}
						im::ItemTooltip([&]{
							if (previewSetup.motherBoard) {
								showSetupOverviewTooltip(*previewSetup.motherBoard);
							} else {
								showNonExistingPreview();
							}
						});
					}
				};

				im::Combo("##defaultSetup", currentDefault.c_str(), [&]{
					for (auto& setup: setups) {
						showSetup(setup);
					}
					if (!contains(setups, currentSaveAtExitName)) {
						showSetup(currentSaveAtExitName);
					}
				});
			});
			ImGui::Separator();
			ImGui::TextUnformatted("When openMSX exits:");
			im::Indent([&] {
				ImGui::TextUnformatted("Save setup depth level");
				auto& depthSetting = manager.getReactor().getSaveSetupAtExitDepthSetting();
				auto currentDepth = depthSetting.getEnum();
				auto newDepth = showSetupDepthLevelSelector("##empty", true, currentDepth);
				im::Disabled(currentDepth == NONE, [&] {
					ImGui::TextUnformatted("as");
					InputText("##save-setup-name", manager.getReactor().getSaveSetupAtExitNameSetting());
					HelpMarker("The setup name given here will be used when saving the setup at exit. "
						"Select 'None' for the depth level to not save the current setup at exit.");
				});
				if (newDepth != currentDepth) {
					depthSetting.setEnum(newDepth);
				}
			});
		});

		ImGui::Separator();

		if (motherBoard) {
			const auto& controller = motherBoard->getMSXCommandController();
			if (auto* firmwareSwitch = dynamic_cast<BooleanSetting*>(controller.findSetting("firmwareswitch"))) {
				Checkbox(hotKey, "Firmware switch", *firmwareSwitch);
			}
		}

		auto& pauseSetting = reactor.getGlobalSettings().getPauseSetting();
		bool pause = pauseSetting.getBoolean();
		if (auto shortCut = getShortCutForCommand(hotKey, "toggle pause");
		    ImGui::MenuItem("Pause", shortCut.c_str(), &pause)) {
			pauseSetting.setBoolean(pause);
		}

		if (auto shortCut = getShortCutForCommand(hotKey, "reset");
		    ImGui::MenuItem("Reset", shortCut.c_str(), nullptr, motherBoard != nullptr)) {
			manager.executeDelayed(TclObject("reset"));
		}

		auto& powerSetting = reactor.getGlobalSettings().getPowerSetting();
		bool power = powerSetting.getBoolean();
		if (auto shortCut = getShortCutForCommand(hotKey, "toggle power");
		    ImGui::MenuItem("Power", shortCut.c_str(), &power)) {
			powerSetting.setBoolean(power);
		}

		ImGui::Separator();
		ImGui::MenuItem("Test MSX hardware", nullptr, &showTestHardware);
	});

	confirmDialog.execute();

	if (!loadSetupOpen && !setupSettingsOpen && previewSetup.motherBoard) {
		manager.executeDelayed([this] {
			previewSetup.motherBoard.reset();
		});
	}
}

void ImGuiMachine::showRecentMachinesMenu()
{
	// grayed-out as long as no machine has been selected via the GUI, and also
	// when none of the remembered machines exists (anymore)
	bool anyMachine = std::ranges::any_of(recentMachines, [&](const auto& item) {
		return findMachineInfo(item) != nullptr;
	});
	im::Menu("Recent machines", anyMachine, [&]{
		// don't switch machine (and thus modify 'recentMachines') while iterating over it
		std::string selectedMachine;
		for (const auto& [i, item] : enumerate(recentMachines)) {
			auto* info = findMachineInfo(item);
			if (!info) continue;
			bool ok = getTestResult(*info).empty();
			im::StyleColor(!ok, ImGuiCol_Text, getColor(imColor::ERROR), [&]{
				if (ImGui::MenuItem(tmpStrCat(info->displayName, "##", i).c_str()) && ok) {
					selectedMachine = info->configName;
				}
			});
			if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_NoSharedDelay | ImGuiHoveredFlags_Stationary)) {
				im::ItemTooltip([&]{
					printConfigInfo(*info);
				});
			}
		}
		if (!selectedMachine.empty()) {
			manager.executeDelayed(makeTclList("machine", selectedMachine));
			addRecentItem(recentMachines, selectedMachine);
		}
	});
}

void ImGuiMachine::signalQuit()
{
	previewSetup.motherBoard.reset();
}

void ImGuiMachine::loadPreviewSetup()
{
	manager.executeDelayed([this] {
		try {
			// already reset, so that it's also gone in case of an exception
			previewSetup.motherBoard.reset();
			previewSetup.lastExceptionMessage.clear();
			auto newBoard = manager.getReactor().createEmptyMotherBoard();
			// Only for showing a preview, the setup isn't loaded: don't
			// show the messages of instantiating its parts.
			newBoard->getMSXCliComm().setSuppressMessages(true);
			XmlInputArchive in(previewSetup.fullName);
			in.serialize("machine", *newBoard);
			previewSetup.motherBoard = newBoard;
		} catch (MSXException& e) {
			previewSetup.lastExceptionMessage = e.getMessage();
		}
	});
}

void ImGuiMachine::showNonExistingPreview()
{
	if (previewSetup.lastExceptionMessage.empty()) {
		ImGui::TextUnformatted("Nothing to preview...");
	} else {
		im::StyleColor(ImGuiCol_Text, getColor(imColor::ERROR), [&]{
			im::TextWrapPos(ImGui::GetFontSize() * 50.0f, [&] {
				ImGui::StrCat("Setup ", previewSetup.name, " cannot be loaded:");
				ImGui::TextUnformatted(previewSetup.lastExceptionMessage);
			});
		});
	}
}

void ImGuiMachine::showSetupOverviewView(MSXMotherBoard& motherBoard)
{
	const ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_DefaultOpen;
	if (auto* info = findMachineInfo(motherBoard.getMachineName())) {
		ImGui::TextUnformatted(info->displayName);
		showSetupOverviewMachine(*info);
	}
	showSetupOverviewExtensions(motherBoard, Mode::VIEW, flags);
	showSetupOverviewConnectors(motherBoard, Mode::VIEW, flags);
	showSetupOverviewMedia(motherBoard, Mode::VIEW, flags);
	showSetupOverviewState(motherBoard, flags);
}
void ImGuiMachine::showSetupOverviewSave(MSXMotherBoard& motherBoard)
{
	if (auto* info = findMachineInfo(motherBoard.getMachineName())) {
		showSetupOverviewMachine(*info);
	}
	auto colorDisabled = getColor(imColor::TEXT_DISABLED);
	im::StyleColor(saveSetupDepth < SetupDepth::EXTENSIONS, ImGuiCol_Text, colorDisabled, [&]{
		showSetupOverviewExtensions(motherBoard, Mode::VIEW);
	});
	im::StyleColor(saveSetupDepth < SetupDepth::CONNECTORS, ImGuiCol_Text, colorDisabled, [&]{
		showSetupOverviewConnectors(motherBoard, Mode::VIEW);
	});
	im::StyleColor(saveSetupDepth < SetupDepth::MEDIA, ImGuiCol_Text, colorDisabled, [&]{
		showSetupOverviewMedia(motherBoard, Mode::VIEW);
	});
	im::StyleColor(saveSetupDepth < SetupDepth::COMPLETE_STATE, ImGuiCol_Text, colorDisabled, [&]{
		showSetupOverviewState(motherBoard);
	});
}
void ImGuiMachine::showSetupOverviewTooltip(MSXMotherBoard& motherBoard)
{
	const ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_Bullet;
	if (auto* info = findMachineInfo(motherBoard.getMachineName())) {
		ImGui::TextUnformatted(info->displayName);
	}
	showSetupOverviewExtensions(motherBoard, Mode::VIEW, flags);
	showSetupOverviewConnectors(motherBoard, Mode::VIEW, flags);
	showSetupOverviewMedia(motherBoard, Mode::VIEW, flags);
	showSetupOverviewState(motherBoard, flags);
}
void ImGuiMachine::showSetupOverviewEdit(MSXMotherBoard& motherBoard)
{
	const ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_DefaultOpen;
	if (auto* info = findMachineInfo(motherBoard.getMachineName())) {
		showSetupOverviewMachineEdit(*info);
	}
	showSetupOverviewExtensions(motherBoard, Mode::EDIT, flags);
	showSetupOverviewConnectors(motherBoard, Mode::EDIT, flags);
	showSetupOverviewMedia(motherBoard, Mode::EDIT, flags);
}

void ImGuiMachine::showSetupOverviewMachine(MachineInfo& info)
{
	im::TreeNode(depthNodeNames[SetupDepth::MACHINE].c_str(), [&]{
		// alternatively, put this info in a tooltip instead of a collapsed TreeNode
		printConfigInfo(info);
	});
}

void ImGuiMachine::showSetupOverviewMachineEdit(MachineInfo& info)
{
	im::TreeNodeWithoutID("Machine", ImGuiTreeNodeFlags_DefaultOpen, [&] {
		im::Table("##shared-table", 2, [&] {
			ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthFixed);
			ImGui::TableSetupColumn("Value");
			if (ImGui::TableNextColumn()) {
				ImGui::TextUnformatted("Brand and model");
			}
			if (ImGui::TableNextColumn()) {
				if (ImGui::Selectable(info.displayName.c_str())) {
					selectMachineWindow.raise();
				}
			}
			if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_NoSharedDelay | ImGuiHoveredFlags_Stationary)) {
				im::ItemTooltip([&]{
					printConfigInfo(info);
				});
			}
		});
	});
}

void ImGuiMachine::showSetupOverviewExtensions(MSXMotherBoard& motherBoard, Mode mode, ImGuiTreeNodeFlags flags)
{
	im::TreeNodeWithoutID(depthNodeNames[SetupDepth::EXTENSIONS].c_str(), flags, [&]{
		const auto& slotManager = motherBoard.getSlotManager();
		bool anySlot = false;
		im::Table("##shared-table", 2, [&]{
			ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthFixed);
			ImGui::TableSetupColumn("Value");
			for (auto i : xrange(CartridgeSlotManager::MAX_SLOTS)) {
				if (!slotManager.slotExists(i)) continue;
				anySlot = true;
				if (ImGui::TableNextColumn()) {
					ImGui::StrCat("Cartridge Slot ", char('A' + i), " (", slotManager.getPsSsString(i), ")");
				}
				if (ImGui::TableNextColumn()) {
					const auto* config = slotManager.getConfigForSlot(i);
					if (mode == Mode::EDIT) {
						const std::string currentConfigName = config ?
							(config->getType() == HardwareConfig::Type::EXTENSION ? manager.media->displayNameForExtension(config->getConfigName()) :
							manager.media->displayNameForRom(std::string(config->getRomFilename()), true)) :
							std::string(EMPTY);
						// the popup auto-fits to its fixed-width items, give the (fill-width) combo room
						ImGui::SetNextWindowSizeConstraints({20.0f * ImGui::GetFontSize(), 0.0f}, {FLT_MAX, FLT_MAX});
						im::Menu(strCat(currentConfigName, "##", i).c_str(), [&]{
							manager.media->showExtensionSelector(i, currentConfigName);
							if (config) {
								if (ImGui::Button("Remove")) {
									manager.executeDelayed(makeTclList("remove_extension", config->getName()));
								}
							}
						});
					} else {
						if (config) {
							if (config->getType() == HardwareConfig::Type::EXTENSION) {
								ImGui::TextUnformatted(manager.media->displayNameForExtension(config->getConfigName()));
								if (auto* extInfo = manager.media->findExtensionInfo(config->getConfigName())) {
									manager.media->extensionTooltip(*extInfo);
								}
							} else {
								ImGui::TextDisabledUnformatted(manager.media->displayNameForRom(std::string(config->getRomFilename()), true));
							}
						} else {
							ImGui::TextUnformatted(EMPTY);
						}
					}
				}
			}
			if (!anySlot) {
				ImGui::TextDisabledUnformatted("No cartridge slots present");
			}
			// still, there could be I/O port only extensions present.
			for (const auto& ext : motherBoard.getExtensions()) {
				if (!slotManager.findSlotWith(*ext)) {
					if (ImGui::TableNextColumn()) {
						ImGui::TextUnformatted("I/O only");
					}
					if (ImGui::TableNextColumn()) {
						auto displayName = manager.media->displayNameForExtension(ext->getConfigName());
						if (mode == Mode::EDIT) {
							im::Menu(displayName.c_str(), [&] {
								if (ImGui::Button("Remove")) {
									manager.executeDelayed(makeTclList("remove_extension", ext->getName()));
								}
							});
						} else {
							ImGui::TextUnformatted(displayName);
							if (auto* extInfo = manager.media->findExtensionInfo(ext->getConfigName())) {
								manager.media->extensionTooltip(*extInfo);
							}
						}
					}
				}
			}
		});
	});
}

void ImGuiMachine::showSetupOverviewConnectors(MSXMotherBoard& motherBoard, Mode mode, ImGuiTreeNodeFlags flags)
{
	im::TreeNodeWithoutID(depthNodeNames[SetupDepth::CONNECTORS].c_str(), flags, [&]{
		using enum ImGuiConnector::Mode;
		manager.connector->showPluggables(motherBoard.getPluggingController(), mode == Mode::EDIT ? SUBMENU : VIEW);
	});
}

void ImGuiMachine::showSetupOverviewMedia(MSXMotherBoard& motherBoard, Mode mode, ImGuiTreeNodeFlags flags)
{
	im::TreeNodeWithoutID(depthNodeNames[SetupDepth::MEDIA].c_str(), flags, [&]{
		im::Table("##shared-table", 2, [&]{
			ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthFixed);
			ImGui::TableSetupColumn("Value");
			for (const auto& media : motherBoard.getMediaProviders()) {
				TclObject info;
				media.provider->getMediaInfo(info);
				if (auto target = info.getOptionalDictValue(TclObject("target"))) {
					bool isEmpty = target->getString().empty();
					auto targetStr = isEmpty ? EMPTY : target->getString();

					auto formatMediaName = [&](std::string_view name) {
						if (name.starts_with("hd")) return ImGuiMedia::hdDisplayName(&motherBoard, name);
						constexpr auto multiSlotMediaDeviceTab = std::to_array<std::pair<std::string_view, std::string_view>>({
							{"cart", "Cartridge Slot"},
							{"disk", "Disk Drive"    },
							{"cd"  , "CDROM Drive"   },
							{"ls"  , "LS120 Drive"   },
						});
						for (auto [s, l] : multiSlotMediaDeviceTab) {
							if (name.starts_with(s)) {
								return strCat(l, ' ', char('A' + (name.back() - 'a')));
							}
						}
						constexpr auto singleSlotMediaDeviceTab = std::to_array<std::pair<std::string_view, std::string_view>>({
							{"cassetteplayer" , "Tape Deck"       },
							{"laserdiscplayer", "LaserDisc Player"},
						});
						for (const auto& [s, l] : singleSlotMediaDeviceTab) {
							if (name == s) return std::string(l);
						}
						// fallback in case we add stuff and forget to update the tables (no need to crash on this)
						return std::string(name);
					};

					if (media.name.starts_with("cart")) {
						unsigned num = media.name[4] - 'a';
						const auto& slotManager = motherBoard.getSlotManager();
						if (ImGui::TableNextColumn()) {
							ImGui::StrCat(formatMediaName(media.name), " (", slotManager.getPsSsString(num), ")");
						}
						if (ImGui::TableNextColumn()) {
							auto type = info.getOptionalDictValue(TclObject("type"));
							if (type && type->getString() == "extension") {
								auto displayName = manager.media->displayNameForExtension(targetStr);
								if (mode == Mode::EDIT) {
									im::Menu(strCat(displayName, "##", num).c_str(), [&] {
										if (ImGui::Button("Remove")) {
											const auto* config = slotManager.getConfigForSlot(num);
											manager.executeDelayed(makeTclList("remove_extension", config->getName()));
										}
									});
								} else {
									ImGui::TextDisabledUnformatted(displayName);
								}
							} else {
								auto displayName = isEmpty ? std::string(EMPTY) : manager.media->displayNameForRom(std::string(targetStr), true);
								if (mode == Mode::EDIT) {
									if (ImGui::Selectable(strCat(displayName, "##", media.name).c_str(), false)) {
										manager.media->showMediaWindow(media.name);
									}
								} else {
									ImGui::TextUnformatted(displayName);
								}
								if (!isEmpty) {
									im::ItemTooltip([&]{
										RomType romType = RomType::UNKNOWN;
										if (auto mapper = info.getOptionalDictValue(TclObject("mappertype"))) {
											romType = RomInfo::nameToRomType(mapper->getString());
										}
										ImGuiMedia::printRomInfo(manager, info, targetStr, romType);
									});
								}
							}
						}
					} else if (mode != Mode::EDIT || media.name.starts_with("disk") || media.name.starts_with("cassette")) {
						if (ImGui::TableNextColumn()) {
							ImGui::TextUnformatted(formatMediaName(media.name));
						}
						if (ImGui::TableNextColumn()) {
							if (mode == Mode::EDIT) {
								if (ImGui::Selectable(strCat(FileOperations::getFilename(targetStr), "##", media.name).c_str(), false)) {
									manager.media->showMediaWindow(media.name);
								}
							} else {
								ImGui::TextUnformatted(FileOperations::getFilename(targetStr));
							}
							if (!isEmpty) {
								simpleToolTip(targetStr);
							}
						}
					} else { // all next cases are the EDIT mode of the media which are not cart, disk or cassette....
						auto formattedMediaName = formatMediaName(media.name);
						if (ImGui::TableNextColumn()) {
							ImGui::TextUnformatted(formattedMediaName);
						}
						if (ImGui::TableNextColumn()) {
							im::Menu(strCat(FileOperations::getFilename(targetStr), "##", media.name).c_str(), [&]{
								if (media.name.starts_with("laserdisc")) {
									manager.media->paintLaserDiscMenuContent(media.name, formattedMediaName, *target);
								} else if (media.name.starts_with("hd")) {
									manager.media->paintHardDiskMenuContent(media.name, formattedMediaName, *target, motherBoard);
								} else if (media.name.starts_with("cd")) {
									manager.media->paintCDROMMenuContent(media.name, formattedMediaName, *target);
								}
							});
						}
					}
				}
			}
		});
	});
}

void ImGuiMachine::showSetupOverviewState(MSXMotherBoard& motherBoard, ImGuiTreeNodeFlags flags)
{
	if (auto time = motherBoard.getCurrentTime().toDouble(); time > 0.0) {
		// this is only useful if the time is not 0
		im::TreeNode(depthNodeNames[SetupDepth::COMPLETE_STATE].c_str(), flags, [&]{
			ImGui::StrCat("Machine time: ", formatTime(time));
		});
	}
}


void ImGuiMachine::paint(MSXMotherBoard* motherBoard)
{
	if (selectMachineWindow.open) {
		paintSelectMachine(motherBoard);
	}
	if (showTestHardware) {
		paintTestHardware();
	}
	if (showQuickSetupEditor) {
		ImGui::SetNextWindowSize(ImVec2(0, 0)); // 0,0 will auto-size based on content
		im::Window("Quick Setup Editor", &showQuickSetupEditor, [&]{
			if (motherBoard) {
				showSetupOverviewEdit(*motherBoard);
			} else {
				ImGui::TextUnformatted("No machine present.");
			}
		});
	}
}

void ImGuiMachine::paintSelectMachine(const MSXMotherBoard* motherBoard)
{
	ImGui::SetNextWindowSize(gl::vec2{29, 26} * ImGui::GetFontSize(), ImGuiCond_FirstUseEver);
	im::Window("Select MSX machine", selectMachineWindow, [&]{
		auto& reactor = manager.getReactor();
		auto instances = reactor.getMachineIDs();
		auto currentInstance = reactor.getMachineID();
		if (instances.size() > 1 || currentInstance.empty()) {
			ImGui::TextUnformatted("Instances:"sv);
			HelpMarker("Switch between different machine instances. Right-click to delete an instance.");
			im::Indent([&]{
				float height = (std::min(4.0f, float(instances.size())) + 0.25f) * ImGui::GetTextLineHeightWithSpacing();
				im::ListBox("##empty", {-FLT_MIN, height}, [&]{
					im::ID_for_range(instances.size(), [&](int i) {
						const auto& name = instances[i];
						bool isCurrent = name == currentInstance;
						auto board = reactor.getMachine(name);
						std::string display = [&]{
							if (board) {
								auto configName = board->getMachineName();
								const auto* info = findMachineInfo(configName);
								auto time = board->getCurrentTime().toDouble();
								return strCat(info ? info->displayName : configName, " (", formatTime(time), ')');
							} else {
								return std::string(name);
							}
						}();
						if (ImGui::Selectable(display.c_str(), isCurrent)) {
							manager.executeDelayed(makeTclList("activate_machine", name));
						}
						im::PopupContextItem("instance context menu", [&]{
							if (ImGui::Selectable("Delete instance")) {
								manager.executeDelayed(makeTclList("delete_machine", name));
							}
						});
					});
				});
			});
			ImGui::Separator();
		}

		if (motherBoard) {
			auto configName = motherBoard->getMachineName();
			if (auto* info = findMachineInfo(configName)) {
				std::string display = strCat("Current machine: ", info->displayName);
				im::TreeNode(display.c_str(), [&]{
					printConfigInfo(*info);
				});
			}
			if (newMachineConfig.empty()) newMachineConfig = configName;
			ImGui::Separator();
		}

		auto showMachine = [&](MachineInfo& info, bool doubleClickToSelect) {
			bool ok = getTestResult(info).empty();
			im::StyleColor(!ok, ImGuiCol_Text, getColor(imColor::ERROR), [&]{
				bool selected = info.configName == newMachineConfig;
				if (ImGui::Selectable(info.displayName.c_str(), selected,
						doubleClickToSelect ? ImGuiSelectableFlags_AllowDoubleClick: ImGuiSelectableFlags_None)) {
					newMachineConfig = info.configName;
					if (ok && (doubleClickToSelect ? ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) : true)) {
						selectMachineWindow.open = false; // close window
						manager.executeDelayed(makeTclList("machine", newMachineConfig));
						addRecentItem(recentMachines, newMachineConfig);
					}
				}
				if (selected) {
					if (ImGui::IsWindowAppearing()) ImGui::SetScrollHereY();
				}
				if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_NoSharedDelay | ImGuiHoveredFlags_Stationary)) {
					im::ItemTooltip([&]{
						printConfigInfo(info);
					});
				}
			});
		};

		im::TreeNode("Recently used", recentMachines.empty() ? ImGuiTreeNodeFlags_None : ImGuiTreeNodeFlags_DefaultOpen, [&]{
			if (recentMachines.empty()) {
				ImGui::TextUnformatted("(none)"sv);
			} else {
				im::Combo("##recent", "Switch to recently used machine:", [&]{
					for (const auto& item : recentMachines) {
						if (auto* info = findMachineInfo(item)) {
							showMachine(*info, false);
						}
					}
				});
				simpleToolTip("Replace the current with the selected machine.");
			}
		});
		ImGui::Separator();

		ImGui::TextUnformatted("Available machines:"sv);
		auto& allMachines = getAllMachines();
		auto filterDisplay = tmpStrCat(
			"filter",
			strCat_if(!filterType.empty() || !filterRegion.empty() || !filterString.empty(), ':'),
			strCat_if(!filterType.empty(), ' ', filterType),
			strCat_if(!filterRegion.empty(), ' ', filterRegion),
			strCat_if(!filterString.empty(), ' ', filterString),
			"###filter");
		im::TreeNode(filterDisplay.c_str(), ImGuiTreeNodeFlags_DefaultOpen, [&]{
			displayFilterCombo(filterType, "Type", allMachines);
			displayFilterCombo(filterRegion, "Region", allMachines);
			if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
			ImGui::InputText(ICON_IGFD_FILTER, &filterString);
			simpleToolTip("A list of substrings that must be part of the machine name.\n"
					"\n"
					"For example: enter 'pa' to search for 'Panasonic' machines. "
					"Then refine the search by appending '<space>st' to find the 'Panasonic FS-A1ST' machine.");
		});

		// "filteredMachines": start with all "allMachines" indices. Then (in several steps)
		// remove those indices that should not be shown.
		auto filteredMachines = to_vector(xrange(allMachines.size()));

		bool anyNonWorking = [&]{
			// This test is approximate, it classifies a machine as
			// "working" for as long as we didn't try to parse the
			// machine config file yet (so when the test result is
			// not yet present in the cache).
			auto testNonWorking = [](const MachineInfo& info) {
				return info.testResult // already tested
				   && !info.testResult->empty(); // and non-working
			};
			if (hideNonWorking) {
				// filter the non-working machines
				std::erase_if(filteredMachines, [&](auto idx) {
					return testNonWorking(allMachines[idx]);
				});
				return filteredMachines.size() != allMachines.size();
			} else {
				// only check if there is at least one non-working
				return std::ranges::any_of(allMachines, testNonWorking);
			}
		}();

		applyComboFilter("Type",   filterType,   allMachines, filteredMachines);
		applyComboFilter("Region", filterRegion, allMachines, filteredMachines);
		applyDisplayNameFilter(filterString, allMachines, filteredMachines);

		auto it = std::ranges::find(filteredMachines, newMachineConfig,
			[&](auto idx) { return allMachines[idx].configName; });
		bool inFilteredList = it != filteredMachines.end();
		int selectedIdx = inFilteredList ? narrow<int>(*it) : -1;

		auto bottomSpacing = (anyNonWorking ? 2 : 1) * ImGui::GetFrameHeightWithSpacing();
		im::ListBox("##list", {-FLT_MIN, -bottomSpacing}, [&]{
			im::ListClipper(filteredMachines.size(), selectedIdx, [&](int i) {
				auto idx = filteredMachines[i];
				auto& info = allMachines[idx];
				showMachine(info, true);
			});
		});

		if (anyNonWorking) {
			ImGui::Checkbox("Hide non-working machines", &hideNonWorking);
			HelpMarker("When non-working machines are hidden, you can still use 'Machine > Test MSX hardware' to see more details about (non-)working machines, instead of hovering the cursor on the red item.");
		}

		bool ok = [&]{
			if (!inFilteredList) return false;
			auto* info = findMachineInfo(newMachineConfig);
			if (!info) return false;
			const auto& test = getTestResult(*info);
			return test.empty();
		}();
		im::Disabled(!ok, [&]{
			if (ImGui::Button("Replace current machine")) {
				manager.executeDelayed(makeTclList("machine", newMachineConfig));
			}
			simpleToolTip("Replace the current machine with the selected machine. "
					"Alternatively you can also double click in the list above (in addition that also closes this window).");
			ImGui::SameLine(0.0f, 10.0f);
			if (ImGui::Button("New machine instance")) {
				std::string script = strCat(
					"set id [create_machine]\n"
					"set err [catch {${id}::load_machine ", newMachineConfig, "} error_result]\n"
					"if {$err} {\n"
					"    delete_machine $id\n"
					"    error \"Error activating new machine: $error_result\"\n"
					"} else {\n"
					"    activate_machine $id\n"
					"}\n");
				manager.executeDelayed(TclObject(script));
			}
			simpleToolTip("Create a new machine instance (next to the current machine). "
					"Later you can switch between the different instances (like different tabs in a web browser).");
		});
	});
}

void ImGuiMachine::paintTestHardware()
{
	ImGui::SetNextWindowSize(gl::vec2{41.0f, 32.5f} * ImGui::GetFontSize(), ImGuiCond_FirstUseEver);
	im::Window("Test MSX hardware", &showTestHardware, [&]{
		auto formatNum = [](size_t num, std::string_view text) {
			if (num == 0) {
				return strCat("No ", text, "###", text);
			} else {
				return strCat(num, ' ', text, "###", text);
			}
		};
		auto printList = [](const auto& indices, const auto& infos) {
			auto n = narrow<int>(indices.size());
			auto clamped = std::clamp(narrow_cast<float>(n), 2.5f, 7.5f);
			gl::vec2 listSize{0.0f, clamped * ImGui::GetTextLineHeightWithSpacing()};

			ImGui::SetNextItemWidth(-FLT_MIN);
			im::ListBox("##workingList", listSize, [&]{
				im::ListClipper(n, [&](int i) {
					auto& info = infos[indices[i]];
					ImGui::TextUnformatted(info.displayName);
					assert(info.testResult);
					simpleToolTip(*info.testResult);
				});
			});
		};

		bool doTest = true;

		auto& allMachines = getAllMachines();
		std::vector<size_t> workingMachines, nonWorkingMachines;
		for (auto [idx, info] : enumerate(allMachines)) {
			if (!info.testResult.has_value()) {
				if (!doTest) continue; // only 1 test per iteration
				doTest = false;
			}
			const auto& result = getTestResult(info);
			(result.empty() ? workingMachines : nonWorkingMachines).push_back(idx);
		}
		bool allMachinesTested = allMachines.size() == (workingMachines.size() + nonWorkingMachines.size());

		im::VisuallyDisabled(!allMachinesTested, [&]{
			im::TreeNode("Machines", ImGuiTreeNodeFlags_DefaultOpen, [&]{
				auto workingText = formatNum(workingMachines.size(), "working machines");
				im::TreeNode(workingText.c_str(), [&]{
					printList(workingMachines, allMachines);
				});
				auto nonWorkingText = formatNum(nonWorkingMachines.size(), "non-working machines");
				int flags = nonWorkingMachines.empty() ? 0 : ImGuiTreeNodeFlags_DefaultOpen;
				im::TreeNode(nonWorkingText.c_str(), flags, [&]{
					printList(nonWorkingMachines, allMachines);
				});
			});
		});

		auto& allExtensions = manager.media->getAllExtensions();
		std::vector<size_t> workingExtensions, nonWorkingExtensions;
		for (auto [idx, info] : enumerate(allExtensions)) {
			if (!info.testResult.has_value()) {
				if (!doTest) continue; // only 1 test per iteration
				doTest = false;
			}
			const auto& result = manager.media->getTestResult(info);
			(result.empty() ? workingExtensions : nonWorkingExtensions).push_back(idx);
		}
		bool allExtensionsTested = allExtensions.size() == (workingExtensions.size() + nonWorkingExtensions.size());

		im::VisuallyDisabled(!allExtensionsTested, [&]{
			im::TreeNode("Extensions", ImGuiTreeNodeFlags_DefaultOpen, [&]{
				auto workingText = formatNum(workingExtensions.size(), "working extensions");
				im::TreeNode(workingText.c_str(), [&]{
					printList(workingExtensions, allExtensions);
				});
				auto nonWorkingText = formatNum(nonWorkingExtensions.size(), "non-working extensions");
				int flags = nonWorkingExtensions.empty() ? 0 : ImGuiTreeNodeFlags_DefaultOpen;
				im::TreeNode(nonWorkingText.c_str(), flags, [&]{
					printList(nonWorkingExtensions, allExtensions);
				});

			});
		});

		if (!nonWorkingMachines.empty() || !nonWorkingExtensions.empty()) {
			im::Disabled(!allMachinesTested || !allExtensionsTested, [&]{
				if (ImGui::Button("Copy list of non-working hardware to clipboard")) {
					std::string result;
					auto print = [&](std::string_view label, const auto& indices, const auto& infos) {
						if (!indices.empty()) {
							strAppend(result, "Non-working ", label, ":\n");
							for (auto idx : indices) {
								const auto& info = infos[idx];
								strAppend(result, '\t', info.displayName, " (", info.configName, ")\n",
										"\t\t", *info.testResult, '\n');
							}
							strAppend(result, '\n');
						}
					};
					print("machines", nonWorkingMachines, allMachines);
					print("extensions", nonWorkingExtensions, allExtensions);
					ImGui::SetClipboardText(result.c_str());
				}
			});
		}

		im::Disabled(!allMachinesTested || !allExtensionsTested, [&]{
			if (ImGui::Button("Rerun test")) {
				manager.media->resetExtensionInfo();
				machineInfo.clear();
			}
		});
		ImGui::Separator();
		// TODO: what to do if the folder doesn't exist? Should we go
		// one higher? (But then the button doesn't browse to where it
		// promises to browse to and that may be confusing, e.g. if
		// people put their system roms there...
		if (ImGui::Button("Open user system ROMs folder")) {
			SDL_OpenURL(strCat("file://", FileOperations::getUserDataDir(), "/systemroms").c_str());
		}
		if (ImGui::Button("Open system wide system ROMs folder")) {
			SDL_OpenURL(strCat("file://", FileOperations::getSystemDataDir(), "/systemroms").c_str());
		}
	});
}

std::vector<ImGuiMachine::MachineInfo>& ImGuiMachine::getAllMachines()
{
	if (machineInfo.empty()) {
		machineInfo = parseAllConfigFiles<MachineInfo>(manager, "machines", {"Manufacturer"sv, "Product code"sv});
	}
	return machineInfo;
}

static void amendConfigInfo(MSXMotherBoard& mb, ImGuiMachine::MachineInfo& info)
{
	auto& configInfo = info.configInfo;

	const auto& debugger = mb.getDebugger();
	unsigned ramSize = 0;
	for (const auto& [name, debuggable] : debugger.getDebuggables()) {
		if (debuggable->getDescription() == one_of("memory mapper", "ram")) {
			ramSize += debuggable->getSize();
		}
	}
	configInfo.emplace_back("RAM size", strCat(ramSize / 1024, "kB"));

	if (auto* vdp = dynamic_cast<VDP*>(mb.findDevice("VDP"))) {
		configInfo.emplace_back("VRAM size", strCat(vdp->getVRAM().getSize() / 1024, "kB"));
		configInfo.emplace_back("VDP version", vdp->getVersionString());
	}

	if (auto drives = RealDrive::getDrivesInUse(mb)) {
		configInfo.emplace_back("Disk drives", strCat(narrow<int>(drives->count())));
	}

	const auto& carts = mb.getSlotManager();
	configInfo.emplace_back("Cartridge slots", strCat(carts.getNumberOfSlots()));
}

const std::string& ImGuiMachine::getTestResult(MachineInfo& info)
{
	if (!info.testResult) {
		info.testResult.emplace(); // empty string (for now)

		auto& reactor = manager.getReactor();
		std::string configName = info.configName;
		manager.executeDelayed([&reactor, configName, this]() mutable {
			// don't create extra mb while drawing
			try {
				auto* currentInfo = findMachineInfo(configName);
				if (!currentInfo) return;

				MSXMotherBoard mb(reactor);
				mb.getMSXCliComm().setSuppressMessages(true);
				mb.loadMachine(configName);
				//assert(currentInfo->testResult->empty());
				amendConfigInfo(mb, *currentInfo);
			} catch (const MSXException& e) {
				if (auto* currentInfo = findMachineInfo(configName)) {
					currentInfo->testResult = e.getMessage(); // error
				}
			} catch (const std::exception& e) {
				if (auto* currentInfo = findMachineInfo(configName)) {
					currentInfo->testResult = strCat("std::exception: ", e.what()); // error
				}
			}
		});
	}
	return info.testResult.value();
}

bool ImGuiMachine::printConfigInfo(MachineInfo& info)
{
	const auto& test = getTestResult(info);
	bool ok = test.empty();
	if (ok) {
		im::Table("##machine-info", 2, ImGuiTableFlags_SizingFixedFit, [&]{
			float maxValueWidth = 0.0f;
			for (const auto& [desc, value] : info.configInfo) {
				maxValueWidth = std::max(maxValueWidth, ImGui::CalcTextSize(value).x);
			}
			auto width = std::min(ImGui::GetFontSize() * 20.0f, maxValueWidth);

			ImGui::TableSetupColumn("dummy");
			ImGui::TableSetupColumn("dummy", ImGuiTableColumnFlags_WidthFixed, width);

			for (const auto& [desc, value] : info.configInfo) {
				if (ImGui::TableNextColumn()) {
					ImGui::TextUnformatted(desc);
				}
				if (ImGui::TableNextColumn()) {
					im::TextWrapPos(0.0f, [&] {
						ImGui::TextUnformatted(value);
					});
				}
			}
		});
	} else {
		im::StyleColor(ImGuiCol_Text, getColor(imColor::ERROR), [&]{
			im::TextWrapPos(ImGui::GetFontSize() * 35.0f, [&] {
				ImGui::TextUnformatted(test);
			});
		});
	}
	return ok;
}

ImGuiMachine::MachineInfo* ImGuiMachine::findMachineInfo(std::string_view config)
{
	auto& allMachines = getAllMachines();
	auto it = std::ranges::find(allMachines, config, &MachineInfo::configName);
	return (it != allMachines.end()) ? std::to_address(it) : nullptr;
}

} // namespace openmsx
