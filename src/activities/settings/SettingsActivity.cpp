#include "SettingsActivity.h"

#include <GfxRenderer.h>
#include <HalCapabilities.h>
#include <HalClock.h>
#include <HalDisplay.h>
#include <Logging.h>

#include "CrossPointSettings.h"
#include "DiagnosticScreens.h"
#include "MappedInputManager.h"
#include "SdCardFontGlobals.h"
#include "SettingActionDispatch.h"
#include "SettingsList.h"
#include "SettingsSubmenuActivity.h"
#include "TouchUi.h"
#include "UiFontScale.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "network/OtaBootSwitch.h"

namespace fui = freeink::ui;

bool SettingsActivity::isRowSelectable(const int index) const {
  return index >= 0 && index < listCount() && !rows[index].isSeparator;
}

bool SettingsActivity::releaseBuriedState() {
  // The tab's rows, its submenus and the visible window's labels, in many small blocks across the heap. onEnter()
  // builds them all again.
  std::vector<SettingInfo>().swap(rows);
  std::vector<SettingInfo::SubmenuData>().swap(submenuData);
  for (std::string& label : windowLabels) std::string().swap(label);
  for (std::string& value : windowValues) std::string().swap(value);
  windowCount = 0;
  return true;
}

ScreenMemory::HeapNeed SettingsActivity::heapToEnter() const {
  // The block the tabs' rows share, and what the rows behind the submenus take beside it with their lists of options:
  // 3.9 KB for the fullest tab (Controls, measured on the X3).
  constexpr size_t block = ROWS_AHEAD * sizeof(SettingInfo);
  constexpr size_t SUBMENU_ROWS = 4096;
  return {block + SUBMENU_ROWS, block};
}

void SettingsActivity::onEnter() {
  rows.reserve(ROWS_AHEAD);

  resetUi();
  // Opens on the Display tab with the bar focused; TabbedUiListActivity::onEnter() wires the row
  // and tab actions, points the screen at buildScreen(), and puts focus on the bar.
  prepareTab(0);
  buildRows(0);
  TabbedUiListActivity::onEnter();
  // Another tab when asked for one (the serial CMD:ACT:SETTINGS:<tab>), the way a tap on it goes.
  if (initialTab > 0) selectTab(initialTab);
}

void SettingsActivity::prepareTab(int /*slot*/) {
  // The font rows show the card's families. Their names are read here, on the loop task, not by the render that first
  // draws one of them.
  sdFontSystem.registry().nameCount();
}

void SettingsActivity::rebuildRowsIfShownChanged() {
  bool changed = false;
  for (size_t i = 0; i < shownAnswerCount; ++i) changed |= shownAnswers[i].fn() != shownAnswers[i].shown;
  if (!changed) return;
  prepareTab(selectedTab());
  // The rows that come and go follow the one that decides them, so the selected row keeps its index. Under the lock:
  // the render task draws from the rows this replaces.
  RenderLock lock(*this);
  buildRows(selectedTab());
}

void SettingsActivity::buildRows(const int tab) {
  const StrId category = categoryNames[tab];
  shownAnswerCount = 0;
  // Emptied before the new rows come: the vector keeps its block, and what the rows before held is free for these.
  rows.clear();
  std::vector<SettingInfo::SubmenuData>().swap(submenuData);
  listTapActivation.reset();

  // Rows go in plain; the subcategory separators are inserted at the END, once prepareSubmenus
  // has moved whatever it is going to move into submenus.
  //
  // Inserting them here instead put headings in front of rows that were about to leave. The
  // gesture rows are the case that showed it: four groups' worth of headings went into the
  // Controls tab, then all twenty rows moved into the Gesture actions submenu, and three of the
  // four headings stayed behind with nothing underneath them. Separators describe a list, so
  // they can only be computed once the list has stopped changing -- which is the order
  // MenuListActivity has always used.
  const auto add = [this](SettingInfo row) { rows.push_back(std::move(row)); };

  if (category == StrId::STR_CAT_CONTROLS) {
    add(SettingInfo::Separator(StrId::STR_MENU_BTN_PHYSICAL));
    add(SettingInfo::Action(StrId::STR_REMAP_FRONT_BUTTONS, SettingAction::RemapFrontButtons));
    // The Bluetooth Remote screen, beside the buttons it adds to.
    if constexpr (HalCapabilities::hasBleRadio()) {
      add(std::move(SettingInfo::Action(StrId::STR_BLE_REMOTE, SettingAction::BleRemote).withDisplayGetter([](void*) {
        return std::string(SETTINGS.bleRemote ? tr(STR_STATE_ON) : tr(STR_STATE_OFF));
      })));
    }
  }

  bool sawReaderFontSection = false;
  bool insertedFontDownload = false;
  bool sawIncludeBetaUpdates = false;
  SettingInfo includeBetaUpdatesSetting{};
  // What the reading statistics count, held back to go under the Reading Stats row.
  std::vector<SettingInfo> readingStatsRows;

  auto insertFontDownloadBelowFontSection = [&]() {
    add(std::move(SettingInfo::Action(StrId::STR_FONT_MANAGER, SettingAction::DownloadFonts)
                      .withSubcategory(StrId::STR_MENU_READER_FONT)));
    insertedFontDownload = true;
  };

  // Web-only categories (KOReader Sync, OPDS Browser) are no tab's, so the device UI leaves them out.
  forEachSetting([&](SettingInfo& setting) {
    if (setting.category != category) return;
    if (setting.shownWhen) {
      const bool shown = setting.shownWhen();
      bool known = false;
      for (size_t i = 0; i < shownAnswerCount; ++i) known |= shownAnswers[i].fn == setting.shownWhen;
      if (!known && shownAnswerCount < MAX_SHOWN_ANSWERS) shownAnswers[shownAnswerCount++] = {setting.shownWhen, shown};
      if (!shown) return;
    }
    if (category == StrId::STR_CAT_SYSTEM &&
        (setting.nameId == StrId::STR_USE_CLOCK || setting.nameId == StrId::STR_CLOCK_FORMAT ||
         setting.nameId == StrId::STR_TIMEZONE)) {
      return;
    }
    // On the Bluetooth Remote screen, which the row added above opens.
    if (setting.nameId == StrId::STR_BLE_REMOTE || setting.nameId == StrId::STR_BLE_SWAP_KEYS) return;
    if (setting.nameId == StrId::STR_INCLUDE_BETA_UPDATES) {
      includeBetaUpdatesSetting = std::move(setting);
      sawIncludeBetaUpdates = true;
      return;
    }
    if (setting.nameId == StrId::STR_MIN_SESSION_TIME || setting.nameId == StrId::STR_IDLE_TIME_THRESHOLD) {
      readingStatsRows.push_back(std::move(setting));
      return;
    }
    const bool isReaderFontEntry = category == StrId::STR_CAT_READER && setting.submenu == StrId::STR_MENU_READER_FONT;

    if (!insertedFontDownload && sawReaderFontSection && !isReaderFontEntry) {
      insertFontDownloadBelowFontSection();
    }

    add(std::move(setting));
    if (isReaderFontEntry) sawReaderFontSection = true;
  });

  if (!insertedFontDownload && sawReaderFontSection) {
    insertFontDownloadBelowFontSection();
  }

  // Device-only ACTION items — subcategory drives separator insertion automatically.
  if (category == StrId::STR_CAT_DISPLAY) {
    if (HalCapabilities::vcomCalibrationReadings() > 0) {
      add(std::move(SettingInfo::Action(StrId::STR_CALIBRATE_DISPLAY, SettingAction::CalibrateDisplay)
                        .withSubmenu(StrId::STR_MENU_DISP_REFRESH)
                        .withSubcategory(StrId::STR_MENU_DISP_REFRESH)));
    }
  } else if (category == StrId::STR_CAT_CONTROLS) {
    // Button Actions overview lives at the end of the Button Actions section (same subcategory as
    // the per-button submenus, so no new separator is inserted).
    add(std::move(SettingInfo::Action(StrId::STR_BTN_ACTIONS_OVERVIEW, SettingAction::ButtonActionsOverview)
                      .withSubcategory(StrId::STR_MENU_BTN_ACTIONS)));

#if CP_TOUCH_UI
    // The same thing for touch: where the zones are and what each currently does. Sits beside
    // the gesture rows it summarises. Inside the CP_TOUCH_UI bracket with every other touch-UI
    // row, so a non-touch build does not construct a SettingInfo it will only delete again --
    // the runtime requiring() below is for a multi-board binary, not a substitute for the gate.
    add(std::move(SettingInfo::Action(StrId::STR_GEST_ACTIONS_OVERVIEW, SettingAction::GestureActionsOverview)
                      .withSubcategory(StrId::STR_MENU_GESTURE_ACTIONS)
                      .requiring(SettingRequires::TouchPanel)));
#endif  // CP_TOUCH_UI
  } else if (category == StrId::STR_CAT_READER) {
    add(SettingInfo::Action(StrId::STR_CUSTOMISE_STATUS_BAR, SettingAction::CustomiseStatusBar));
    add(SettingInfo::Action(StrId::STR_READING_PROFILES, SettingAction::ReadingProfiles));
  } else if (category == StrId::STR_CAT_SYSTEM) {
    const auto addAction = [&add](const StrId name, const SettingAction action, const StrId heading) {
      add(std::move(SettingInfo::Action(name, action).withSubcategory(heading)));
    };
    const auto addUpdateRow = [&add](SettingInfo row) { add(std::move(row.withSubmenu(StrId::STR_SYSTEM_UPDATE))); };

    addAction(StrId::STR_LANGUAGE, SettingAction::Language, StrId::STR_NONE_OPT);
    addAction(StrId::STR_KEYBOARD_LAYOUTS, SettingAction::KeyboardLayouts, StrId::STR_NONE_OPT);
    addAction(StrId::STR_WIFI_NETWORKS, SettingAction::Network, StrId::STR_MENU_SYS_NETWORK);
    addAction(StrId::STR_KOREADER_SYNC, SettingAction::KOReaderSync, StrId::STR_MENU_SYS_NETWORK);
    addAction(StrId::STR_OPDS_SERVERS, SettingAction::OPDSBrowser, StrId::STR_MENU_SYS_NETWORK);
    addAction(StrId::STR_CLOCK_SETTINGS, SettingAction::ClockSettings, StrId::STR_MENU_SYS_TOOLS);
    addAction(StrId::STR_WEATHER_SETTINGS, SettingAction::Weather, StrId::STR_MENU_SYS_TOOLS);
    // Every file on the card, images and sidecars included. Housekeeping rather than reading, so it
    // lives here and not on Home, whose browser lists only books.
    addAction(StrId::STR_ALL_FILES, SettingAction::AllFiles, StrId::STR_MENU_SYS_TOOLS);
    addAction(StrId::STR_CLEAR_READING_CACHE, SettingAction::ClearCache, StrId::STR_MENU_SYS_SYSTEM);
    addAction(StrId::STR_SCREEN_REPAIR, SettingAction::ScreenRepair, StrId::STR_MENU_SYS_SYSTEM);

    // A partition table with one app slot (a BOOX Picco on Onyx's stock table) has nowhere to write
    // an update but over the running app, so the System Update submenu does not exist there.
    const bool canSelfUpdate = ota_boot::idleAppPartition() != nullptr;
    if (canSelfUpdate) {
      addUpdateRow(SettingInfo::Separator(StrId::STR_SYSTEM_UPDATE_TYPE1));
      addUpdateRow(SettingInfo::Action(StrId::STR_CHECK_UPDATES, SettingAction::CheckForUpdates));
      if (sawIncludeBetaUpdates) addUpdateRow(std::move(includeBetaUpdatesSetting));
      addUpdateRow(SettingInfo::Separator(StrId::STR_SYSTEM_UPDATE_TYPE2));
    }
    addAction(StrId::STR_READING_STATS, SettingAction::ReadingStats, StrId::STR_MENU_SYS_SYSTEM);
    for (SettingInfo& row : readingStatsRows) add(std::move(row.withSubcategory(StrId::STR_MENU_SYS_SYSTEM)));
    if (canSelfUpdate) {
      addUpdateRow(SettingInfo::Action(StrId::STR_SD_FIRMWARE_UPDATE, SettingAction::SdFirmwareUpdate));
    }
    // addUpdateRow(SettingInfo::Action(StrId::STR_SWITCH_TO_USB_DRIVE, SettingAction::SwitchToUsbDrive));
    addAction(StrId::STR_SYSTEM_INFO, SettingAction::SystemInfo, StrId::STR_MENU_SYS_SYSTEM);
#if ENABLE_BOOT_DIAGNOSTICS_SCREEN
    // Next to System Information, which is where anyone chasing a "the power button did
    // nothing" report already looks.
    addAction(StrId::STR_BOOT_DIAGNOSTICS, SettingAction::BootDiagnostics, StrId::STR_MENU_SYS_SYSTEM);
#endif  // ENABLE_BOOT_DIAGNOSTICS_SCREEN
#if ENABLE_FONT_SCALING_TEST
    // A comparison screen, not a setting: it decides whether the size ladder can ship fewer real
    // faces and scale the rest, which the coverage metrics in bench/font_main.cpp cannot settle.
    addAction(StrId::STR_FONT_SCALING_TEST, SettingAction::FontScalingTest, StrId::STR_MENU_SYS_SYSTEM);
#endif  // ENABLE_FONT_SCALING_TEST
  }

  // The tab ends up holding exactly the rows it will show, grouped under its headings; the same
  // goes for each submenu's own rows.
  SettingInfo::groupRows(rows, submenuData);
}

void SettingsActivity::onExit() {
  TabbedUiListActivity::onExit();
  // In case the theme or the UI font size was changed: here, or by the web page or a serial SET meanwhile.
  applyUiLook();
}

void SettingsActivity::onTabSelected(const int slot) {
  // Under the render lock (enterTab): the tab and its rows change together, or a frame of the tab before reads past the
  // end of the shorter list.
  buildRows(slot);
}

void SettingsActivity::activateIndex(const int index) {
  if (index < 0 || index >= listCount()) {
    return;
  }
  app.clearTapFlash();

  const auto& setting = rows[index];
  if (setting.isSeparator) return;

  const uint8_t themeBefore = SETTINGS.uiTheme;
  const uint8_t fontSizeBefore = SETTINGS.uiFontSize;

  if (setting.usesSelectorActivity) {
    auto selector = createSelectorActivity(setting, renderer, mappedInput);
    if (selector) {
      startActivityForResult(std::move(selector), [this, themeBefore, fontSizeBefore](const ActivityResult&) {
        CrossPointSettings::normalizeDependentSettings(SETTINGS);
        SETTINGS.saveToFile();
        applyUiLookIfChanged(themeBefore, fontSizeBefore);
        rebuildRowsIfShownChanged();
      });
    }
    return;
  }

  if (setting.type == SettingType::ACTION && tryOpenSliderFor(setting.action)) {
    return;
  }

  if (setting.type == SettingType::ACTION) {
    auto resultHandler = [this](const ActivityResult& result, const bool usedWifi) {
      CrossPointSettings::normalizeDependentSettings(SETTINGS);
      SETTINGS.saveToFile();
      if (usedWifi) endRadioLeftOnBySettingAction();
      const auto* menuResult = std::get_if<MenuResult>(&result.data);
      if (menuResult && menuResult->action != -1) {
        auto activity = createActivityForAction(static_cast<SettingAction>(menuResult->action), renderer, mappedInput);
        if (activity) {
          const bool nextUsedWifi = activity->usesWifi();
          startActivityForResult(std::move(activity), [this, nextUsedWifi](const ActivityResult&) {
            CrossPointSettings::normalizeDependentSettings(SETTINGS);
            SETTINGS.saveToFile();
            if (nextUsedWifi) endRadioLeftOnBySettingAction();
          });
        }
      }
    };

    if (setting.action == SettingAction::Submenu) {
      auto it = std::find_if(submenuData.begin(), submenuData.end(),
                             [&setting](const SettingInfo::SubmenuData& d) { return d.id == setting.nameId; });
      if (it != submenuData.end()) {
        startActivityForResult(
            std::make_unique<SettingsSubmenuActivity>(renderer, mappedInput, setting.nameId, it->items),
            [](const ActivityResult&) {});
      }
    } else {
      auto activity = createActivityForAction(setting.action, renderer, mappedInput);
      if (activity) {
        const bool usedWifi = activity->usesWifi();
        startActivityForResult(std::move(activity), [resultHandler, usedWifi](const ActivityResult& result) {
          resultHandler(result, usedWifi);
        });
      }
    }
    return;
  }

  setting.toggleValue();
  CrossPointSettings::normalizeDependentSettings(SETTINGS);
  SETTINGS.saveToFile();
  applyUiLookIfChanged(themeBefore, fontSizeBefore);
  // Last use of `setting`: a rebuild replaces the row it refers to.
  rebuildRowsIfShownChanged();
  // Repaint: nothing else will. Every other way this list changes asks for an
  // update -- moveSelectionTo(), the swipe handler, routeListTouch() -- but the
  // Confirm path in the list controller calls activateIndex() and
  // returns, so an inline toggle would change and persist the value while the
  // row kept showing the old one until some later event forced a render.
  // MenuListActivity::toggleCurrentItem() does this too, which is why the
  // submenus were never affected.
  //
  // Whole-screen rather than the one row on purpose: normalizeDependentSettings()
  // may have changed other rows' values as well.
  requestUpdate();
}

// Until a change showed only once Settings closed, and on the C3s it still does (HalCapabilities::defersUiLookChange).
// onExit() applies both everywhere, also for a change the web page or the serial SET made meanwhile. Under the
// exclusive lock: reload() replaces the theme object, which a render pass in flight is still reading, and the render
// task drops the plain mutex mid-pass. From PR #855 (trungtypo), which did this for the font size on every board and
// for the theme on one.
void SettingsActivity::applyUiLookIfChanged(const uint8_t themeBefore, const uint8_t fontSizeBefore) {
  if (HalCapabilities::defersUiLookChange()) return;
  if (SETTINGS.uiTheme == themeBefore && SETTINGS.uiFontSize == fontSizeBefore) return;
  {
    RenderLock lock{RenderLock::ExclusiveActivityAccess{}};
    applyUiLook();
    resetUi();
  }
}

void SettingsActivity::materializeListWindow() {
  windowFirst = static_cast<uint16_t>(std::max(0, std::min(activeNav().top, listCount())));
  windowCount = static_cast<uint16_t>(
      std::min(static_cast<size_t>(listCount() - windowFirst), static_cast<size_t>(LIST_WINDOW_CAPACITY)));
  for (uint16_t offset = 0; offset < windowCount; ++offset) {
    const size_t index = windowFirst + offset;
    const auto& setting = rows[index];
    windowLabels[offset] =
        setting.isSeparator && setting.nameId != StrId::STR_NONE_OPT ? I18N.get(setting.nameId) : setting.getTitle();
    // A TOGGLE row gets fui::list's switch rather than the words ON/OFF: ListItem::toggle
    // replaces the value slot with the same widget ToggleRowProps draws, and the switch visuals
    // are already inside list(), so this is a flag rather than new drawing code. The value string
    // is skipped for those rows -- list() ignores it when toggle is set, so building it would be
    // a std::string per row per render for nothing.
    const bool isToggle = !setting.isSeparator && setting.type == SettingType::TOGGLE;
    windowValues[offset] = isToggle ? std::string{} : setting.getDisplayValue();
    auto& row = windowItems[offset];
    row = {};
    row.label = windowLabels[offset].c_str();
    row.value = windowValues[offset].empty() ? nullptr : windowValues[offset].c_str();
    row.toggle = isToggle;
    row.toggleChecked = isToggle && setting.getToggleState();
    row.actionValue = static_cast<int16_t>(index);
    row.enabled = !setting.isSeparator;
    row.isHeader = setting.isSeparator;
  }
}

void SettingsActivity::buildScreen(UiScreen& screen) {
  // The tab bar sits directly under the header; the list stops above the line Base keeps for the
  // version drawChrome() gives the header.
  layoutListArea(screen, 0, 0, /*spacer=*/false, CROSSPOINT_VERSION);

  buildTabBar(screen);
  screen.spacer(static_cast<int16_t>(UITheme::getInstance().getMetrics().verticalSpacing));

  auto props = listProps(screen);
  props.count = static_cast<uint16_t>(listCount());
  syncListViewport(screen, props);
  materializeListWindow();
  props.items = windowItems.data();
  props.itemsWindowFirst = windowFirst;
  props.itemsWindowCount = windowCount;
  noteListSelection(props);
  screen.list(props);
}

int16_t SettingsActivity::tabBarHeight() const {
  return static_cast<int16_t>(UITheme::getInstance().getMetrics().tabBarHeight);
}

void SettingsActivity::onBackFromTabs() {
  SETTINGS.saveToFile();
  onGoHome();
}

void SettingsActivity::drawChrome() {
  GUI.drawHeader(renderer, listHeaderRect(), tr(STR_SETTINGS_TITLE), CROSSPOINT_VERSION);
}

const char* SettingsActivity::footerConfirmLabel() const {
  // Confirm means "next tab" while the bar holds focus and "toggle" on a row, so the hint names
  // the category it would move to rather than a generic label.
  return selectedPosition() == 0 ? I18N.get(categoryNames[(selectedTab() + 1) % categoryCount]) : tr(STR_TOGGLE);
}

// Identical to UiListActivity::render() apart from the last line: this screen returns from a
// settings change that may have altered the theme, and on X3 the first frame after that needs a
// HALF refresh to clear the previous look rather than the FAST one the base ships.
void SettingsActivity::render(RenderLock&&) {
  renderer.clearScreen();
  drawChrome();
  renderUi();
  for (int pass = 0; pass < 8 && listMoved(); ++pass) {
    renderer.clearScreen();
    drawChrome();
    renderUi();
  }
  publishListWindow();
  drawFooter();

  // An owed clean is paid at the first frame after entering, returning from a child or changing tab: the debt decides
  // (RefreshPolicy.h).
  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
}
