#include "SettingActionDispatch.h"

#include <HalCapabilities.h>
#include <Logging.h>
#include <Memory.h>
#include <WiFi.h>

#include "BleRemoteActivity.h"
#include "BootDiagnosticsActivity.h"
#include "ButtonActionsOverviewActivity.h"
#include "ButtonRemapActivity.h"
#include "ClearCacheActivity.h"
#include "ClockSettingsActivity.h"
#include "DetectTimezoneActivity.h"
#include "DiagnosticScreens.h"
#include "DictionarySelectionActivity.h"
#include "DisplayCalibrationActivity.h"
#include "EnumSelectionActivity.h"
#include "FontDownloadActivity.h"
#include "FontScalingTestActivity.h"
#include "FontSelectionActivity.h"
#include "GestureActionsOverviewActivity.h"
#include "KOReaderSettingsActivity.h"
#include "KeyboardLayoutsActivity.h"
#include "LanguageSelectActivity.h"
#include "OpdsServerListActivity.h"
#include "OtaUpdateActivity.h"
#include "ReadingProfilesActivity.h"
#include "ReadingStatsActivity.h"
#include "ScreenRepairActivity.h"
#include "SdCardFontGlobals.h"
#include "SdFirmwareUpdateActivity.h"
#include "SilentRestart.h"
#include "StatusBarSettingsActivity.h"
#include "SwitchToUsbDriveActivity.h"
#include "SyncTimeActivity.h"
#include "SystemInformationActivity.h"
#include "activities/home/FileBrowserActivity.h"
#include "activities/network/WifiSelectionActivity.h"
#include "activities/weather/WeatherSettingsActivity.h"
#include "network/WifiSessionEnd.h"

std::unique_ptr<Activity> createActivityForAction(SettingAction action, GfxRenderer& renderer,
                                                  MappedInputManager& mappedInput) {
  switch (action) {
    case SettingAction::RemapFrontButtons:
      return std::make_unique<ButtonRemapActivity>(renderer, mappedInput);
    case SettingAction::ButtonActionsOverview:
      return std::make_unique<ButtonActionsOverviewActivity>(renderer, mappedInput);
#if CP_TOUCH_UI
    case SettingAction::GestureActionsOverview:
      return std::make_unique<GestureActionsOverviewActivity>(renderer, mappedInput);
#endif
    case SettingAction::CustomiseStatusBar:
      return std::make_unique<StatusBarSettingsActivity>(renderer, mappedInput);
    case SettingAction::ReadingProfiles:
      return std::make_unique<ReadingProfilesActivity>(renderer, mappedInput, ReadingProfilesActivity::Mode::Manage);
    case SettingAction::DownloadFonts:
      return std::make_unique<FontDownloadActivity>(renderer, mappedInput);
    case SettingAction::ClockSettings:
      return std::make_unique<ClockSettingsActivity>(renderer, mappedInput);
    case SettingAction::KOReaderSync:
      return std::make_unique<KOReaderSettingsActivity>(renderer, mappedInput);
    case SettingAction::OPDSBrowser:
      return std::make_unique<OpdsServerListActivity>(renderer, mappedInput);
    case SettingAction::Network:
      return std::make_unique<WifiSelectionActivity>(renderer, mappedInput, false);
    case SettingAction::ClearCache:
      return std::make_unique<ClearCacheActivity>(renderer, mappedInput);
    case SettingAction::ScreenRepair:
      return std::make_unique<ScreenRepairActivity>(renderer, mappedInput);
    case SettingAction::CalibrateDisplay:
      return std::make_unique<DisplayCalibrationActivity>(renderer, mappedInput);
    case SettingAction::CheckForUpdates:
      return std::make_unique<OtaUpdateActivity>(renderer, mappedInput);
    case SettingAction::SdFirmwareUpdate:
      return std::make_unique<SdFirmwareUpdateActivity>(renderer, mappedInput);
    case SettingAction::AllFiles:
      return std::make_unique<FileBrowserActivity>(renderer, mappedInput, "/", std::string{},
                                                   FileBrowserActivity::Mode::AllFiles);
    case SettingAction::BleRemote:
      // Where no BLE host is linked the row does not exist, and the screen's code is dropped.
      if constexpr (HalCapabilities::hasBleRadio()) return std::make_unique<BleRemoteActivity>(renderer, mappedInput);
      return nullptr;
    case SettingAction::SwitchToUsbDrive:
      return std::make_unique<SwitchToUsbDriveActivity>(renderer, mappedInput);
    case SettingAction::Language:
      return std::make_unique<LanguageSelectActivity>(renderer, mappedInput);
    case SettingAction::KeyboardLayouts:
      return std::make_unique<KeyboardLayoutsActivity>(renderer, mappedInput);
    case SettingAction::Weather:
      return std::make_unique<WeatherSettingsActivity>(renderer, mappedInput);
    case SettingAction::SystemInfo:
      return std::make_unique<SystemInformationActivity>(renderer, mappedInput);
    // Developer screens (DiagnosticScreens.h). A build without them offers no row that asks.
    case SettingAction::BootDiagnostics:
#if ENABLE_BOOT_DIAGNOSTICS_SCREEN
      return std::make_unique<BootDiagnosticsActivity>(renderer, mappedInput);
#else
      return nullptr;
#endif
    case SettingAction::FontScalingTest:
#if ENABLE_FONT_SCALING_TEST
      return std::make_unique<FontScalingTestActivity>(renderer, mappedInput);
#else
      return nullptr;
#endif
    case SettingAction::SyncTime:
      return std::make_unique<SyncTimeActivity>(renderer, mappedInput);
    case SettingAction::DetectTimezone:
      return std::make_unique<DetectTimezoneActivity>(renderer, mappedInput);
    case SettingAction::ReadingStats:
      return std::make_unique<ReadingStatsActivity>(renderer, mappedInput);
    case SettingAction::DictionarySelect:
      return std::make_unique<DictionarySelectionActivity>(renderer, mappedInput);
    case SettingAction::Submenu:
    case SettingAction::None:
      return nullptr;
  }
  return nullptr;
}

std::unique_ptr<Activity> createSelectorActivity(const SettingInfo& setting, GfxRenderer& renderer,
                                                 MappedInputManager& mappedInput) {
  // Font-family settings keep their dedicated selector: it enumerates SD-card font
  // families (which aren't part of the setting's static enum list) on top of the
  // built-in families.
  if (setting.valueGetter == fontFamilyDynamicGetter) {
    return std::make_unique<FontSelectionActivity>(renderer, mappedInput);
  }
  if (setting.nameId == StrId::STR_FONT_FAMILY && setting.type == SettingType::ENUM) {
    return std::make_unique<FontSelectionActivity>(renderer, mappedInput, setting);
  }

  if (setting.type != SettingType::ENUM) return nullptr;
  auto selector = makeUniqueNoThrow<EnumSelectionActivity>(renderer, mappedInput, setting);
  if (selector && setting.valueGetter == backupFontDynamicGetter) {
    // A .cpfont reading font has the font area to itself (SdCardFontSystem::ensureLoaded): no family beside it.
    selector->withNote(sdFontSystem.drawsAlone(SETTINGS.sdFontFamilyName) ? StrId::STR_BACKUP_FONT_CPFONT
                                                                          : StrId::STR_BACKUP_FONT_HINT);
  }
  if (selector && setting.nameId == StrId::STR_FONT_WEIGHT) selector->withNote(StrId::STR_FONT_WEIGHT_HINT);
  return selector;
}

void endRadioLeftOnBySettingAction() {
  if (WiFi.getMode() == WIFI_MODE_NULL) return;
  LOG_DBG("SET", "Settings action left the radio up; ending the session");
  if (wifi_session::end("SET") == wifi_session::Exit::Reboot) silentRestartToSettings();
}
