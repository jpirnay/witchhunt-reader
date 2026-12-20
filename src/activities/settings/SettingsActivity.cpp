#include "SettingsActivity.h"

#include <GfxRenderer.h>
#include <HalCapabilities.h>
#include <HalClock.h>
#include <HalDisplay.h>
#include <Logging.h>

#include <cstring>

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

bool SettingsActivity::usesAccordion() const { return SETTINGS.uiTheme == CrossPointSettings::INX; }

const std::vector<SettingInfo>& SettingsActivity::categoryRows(int category) const {
  const std::vector<SettingInfo>* groups[] = {&displaySettings, &readerSettings, &controlsSettings, &systemSettings};
  return *groups[category];
}

void SettingsActivity::rebuildAccordion() {
  accordion.clear();
  for (int group = 0; group < categoryCount; ++group) {
    accordion.push_back({group, -1});
    if (!(expandedCategories & (1u << group))) continue;
    for (int i = 0; i < static_cast<int>(categoryRows(group).size()); ++i) accordion.push_back({group, i});
  }
  settingsCount = static_cast<int>(accordion.size());
}

const SettingInfo& SettingsActivity::settingAt(int index) const {
  if (accordion.empty()) return (*currentSettings)[index];
  const auto row = accordion[index];
  return categoryRows(row.category)[row.index];
}

bool SettingsActivity::isRowSelectable(const int index) const {
  return index >= 0 && index < settingsCount && ((!accordion.empty() && accordion[index].index < 0) || !settingAt(index).isSeparator);
}

bool SettingsActivity::releaseBuriedState() {
  // The four tabs' rows, the submenus and the visible window's labels: ~80 SettingInfo rows with
  // their label vectors, in many small blocks across the heap. onEnter() builds them all again.
  std::vector<SettingInfo>().swap(displaySettings);
  std::vector<SettingInfo>().swap(readerSettings);
  std::vector<SettingInfo>().swap(controlsSettings);
  std::vector<SettingInfo>().swap(systemSettings);
  std::vector<SettingInfo::SubmenuData>().swap(submenuData);
  for (std::string& label : windowLabels) std::string().swap(label);
  for (std::string& value : windowValues) std::string().swap(value);
  std::vector<CategoryRow>().swap(accordion);
  currentSettings = nullptr;
  settingsCount = 0;
  windowCount = 0;
  return true;
}

void SettingsActivity::onEnter() {
  buildRows();

  resetUi();
  // Opens on the Display tab with the bar focused; TabbedUiListActivity::onEnter() wires the row
  // and tab actions, points the screen at buildScreen(), and puts focus on the bar.
  enterCategory(0);
  TabbedUiListActivity::onEnter();
  if (usesAccordion()) activeNav().requestSelection(0);
  // Another tab when asked for one (the serial CMD:ACT:SETTINGS:<tab>), the way a tap on it goes.
  if (initialTab > 0) {
    if (usesAccordion() && initialTab < categoryCount) {
      expandedCategories = 1u << initialTab;
      rebuildAccordion();
      activeNav().requestSelection(0);
    } else {
      selectTab(initialTab);
    }
  }
}

void SettingsActivity::rebuildRowsIfShownChanged() {
  bool changed = false;
  for (size_t i = 0; i < shownAnswerCount; ++i) changed |= shownAnswers[i].fn() != shownAnswers[i].shown;
  if (!changed) return;
  // The rows that come and go follow the one that decides them, so the selected row keeps its index.
  buildRows();
  enterCategory(selectedTab());
}

void SettingsActivity::buildRows() {
  shownAnswerCount = 0;
  // Build per-category vectors from the shared settings list.
  // addTo tracks the last subcategory per vector and automatically inserts a separator
  // row whenever a setting carries a new subcategory label.
  displaySettings.clear();
  readerSettings.clear();
  controlsSettings.clear();
  systemSettings.clear();
  submenuData.clear();
  displaySettings.reserve(20);
  readerSettings.reserve(30);
  controlsSettings.reserve(8);
  systemSettings.reserve(20);
  submenuData.reserve(4);

  // Rows go in plain; the subcategory separators are inserted at the END, once prepareSubmenus
  // has moved whatever it is going to move into submenus.
  //
  // Inserting them here instead put headings in front of rows that were about to leave. The
  // gesture rows are the case that showed it: four groups' worth of headings went into the
  // Controls tab, then all twenty rows moved into the Gesture actions submenu, and three of the
  // four headings stayed behind with nothing underneath them. Separators describe a list, so
  // they can only be computed once the list has stopped changing -- which is the order
  // MenuListActivity has always used.
  auto addTo = [](std::vector<SettingInfo>& vec, const SettingInfo& s) { vec.push_back(s); };
  auto addToMoved = [](std::vector<SettingInfo>& vec, SettingInfo s) { vec.push_back(std::move(s)); };

  bool sawReaderFontSection = false;
  bool insertedFontDownload = false;
  bool sawIncludeBetaUpdates = false;
  SettingInfo includeBetaUpdatesSetting{};

  auto insertFontDownloadBelowFontSection = [&]() {
    auto fontDownload = SettingInfo::Action(StrId::STR_FONT_MANAGER, SettingAction::DownloadFonts);
    fontDownload.withSubcategory(StrId::STR_MENU_READER_FONT);
    addToMoved(readerSettings, std::move(fontDownload));
    insertedFontDownload = true;
  };

  forEachSetting([&](const SettingInfo& setting) {
    if (setting.category == StrId::STR_NONE_OPT) return;
    if (setting.shownWhen) {
      const bool shown = setting.shownWhen();
      bool known = false;
      for (size_t i = 0; i < shownAnswerCount; ++i) known |= shownAnswers[i].fn == setting.shownWhen;
      if (!known && shownAnswerCount < MAX_SHOWN_ANSWERS) shownAnswers[shownAnswerCount++] = {setting.shownWhen, shown};
      if (!shown) return;
    }
    if (setting.category == StrId::STR_CAT_SYSTEM &&
        (setting.nameId == StrId::STR_USE_CLOCK || setting.nameId == StrId::STR_CLOCK_FORMAT ||
         setting.nameId == StrId::STR_TIMEZONE)) {
      return;
    }
    // On the Bluetooth Remote screen, which the row added below opens.
    if (setting.nameId == StrId::STR_BLE_REMOTE || setting.nameId == StrId::STR_BLE_SWAP_KEYS) return;
    // Enrich font-family entries with SD card families discovered at boot.
    // The row is the walk's temporary; the screen keeps its own copy, and only that is enriched.
    SettingInfo enriched = setting;
    if (setting.key &&
        (std::strcmp(setting.key, "fontFamily") == 0 || std::strcmp(setting.key, "txtFontFamily") == 0)) {
      const uint8_t n = fontFamilyOptionCount();
      enriched.enumLabels.clear();
      enriched.enumLabels.reserve(n);
      for (uint8_t i = 0; i < n; i++) enriched.enumLabels.push_back(fontFamilyOptionLabel(i));
    }
    if (enriched.nameId == StrId::STR_INCLUDE_BETA_UPDATES) {
      includeBetaUpdatesSetting = enriched;
      sawIncludeBetaUpdates = true;
      return;
    }
    const bool isReaderFontEntry =
        enriched.category == StrId::STR_CAT_READER &&
        (enriched.submenu == StrId::STR_MENU_READER_FONT || enriched.submenu == StrId::STR_MENU_TXT_FONT);

    if (!insertedFontDownload && sawReaderFontSection && !isReaderFontEntry) {
      insertFontDownloadBelowFontSection();
    }

    if (enriched.category == StrId::STR_CAT_DISPLAY) {
      addTo(displaySettings, enriched);
    } else if (enriched.category == StrId::STR_CAT_READER) {
      addTo(readerSettings, enriched);
    } else if (enriched.category == StrId::STR_CAT_CONTROLS) {
      addTo(controlsSettings, enriched);
    } else if (enriched.category == StrId::STR_CAT_SYSTEM) {
      addTo(systemSettings, enriched);
    }
    if (isReaderFontEntry) sawReaderFontSection = true;

    // Web-only categories (KOReader Sync, OPDS Browser) are skipped for device UI
  });

  if (!insertedFontDownload && sawReaderFontSection) {
    insertFontDownloadBelowFontSection();
  }

  // Device-only ACTION items — subcategory drives separator insertion automatically.
  // The Bluetooth Remote screen, beside the buttons it adds to.
  if constexpr (HalCapabilities::hasBleRadio()) {
    controlsSettings.insert(
        controlsSettings.begin(),
        std::move(SettingInfo::Action(StrId::STR_BLE_REMOTE, SettingAction::BleRemote).withDisplayGetter([](void*) {
          return std::string(SETTINGS.bleRemote ? tr(STR_STATE_ON) : tr(STR_STATE_OFF));
        })));
  }
  if constexpr (!HalCapabilities::powerAndTouchOnly()) {
    controlsSettings.insert(controlsSettings.begin(),
                            SettingInfo::Action(StrId::STR_REMAP_FRONT_BUTTONS, SettingAction::RemapFrontButtons));
    controlsSettings.insert(controlsSettings.begin(), SettingInfo::Separator(StrId::STR_MENU_BTN_PHYSICAL));

    // Button Actions overview lives at the end of the Button Actions section (same subcategory as
    // the per-button submenus, so no new separator is inserted).
    addToMoved(controlsSettings,
               std::move(SettingInfo::Action(StrId::STR_BTN_ACTIONS_OVERVIEW, SettingAction::ButtonActionsOverview)
                             .withSubcategory(StrId::STR_MENU_BTN_ACTIONS)));
  }

#if CP_TOUCH_UI
  // The same thing for touch: where the zones are and what each currently does. Sits beside
  // the gesture rows it summarises. Inside the CP_TOUCH_UI bracket with every other touch-UI
  // row, so a non-touch build does not construct a SettingInfo it will only delete again --
  // the runtime requiring() below is for a multi-board binary, not a substitute for the gate.
  addToMoved(controlsSettings,
             std::move(SettingInfo::Action(StrId::STR_GEST_ACTIONS_OVERVIEW, SettingAction::GestureActionsOverview)
                           .withSubcategory(StrId::STR_MENU_GESTURE_ACTIONS)
                           .requiring(SettingRequires::TouchPanel)));
#endif  // CP_TOUCH_UI

  addToMoved(readerSettings, SettingInfo::Action(StrId::STR_CUSTOMISE_STATUS_BAR, SettingAction::CustomiseStatusBar));

  addToMoved(systemSettings, SettingInfo::Action(StrId::STR_LANGUAGE, SettingAction::Language));
  addToMoved(systemSettings, SettingInfo::Action(StrId::STR_KEYBOARD_LAYOUTS, SettingAction::KeyboardLayouts));
  addToMoved(systemSettings, std::move(SettingInfo::Action(StrId::STR_WIFI_NETWORKS, SettingAction::Network)
                                           .withSubcategory(StrId::STR_MENU_SYS_NETWORK)));
  addToMoved(systemSettings, std::move(SettingInfo::Action(StrId::STR_KOREADER_SYNC, SettingAction::KOReaderSync)
                                           .withSubcategory(StrId::STR_MENU_SYS_NETWORK)));
  addToMoved(systemSettings, std::move(SettingInfo::Action(StrId::STR_OPDS_SERVERS, SettingAction::OPDSBrowser)
                                           .withSubcategory(StrId::STR_MENU_SYS_NETWORK)));
  addToMoved(systemSettings, std::move(SettingInfo::Action(StrId::STR_CLOCK_SETTINGS, SettingAction::ClockSettings)
                                           .withSubcategory(StrId::STR_MENU_SYS_TOOLS)));
  addToMoved(systemSettings, std::move(SettingInfo::Action(StrId::STR_WEATHER_SETTINGS, SettingAction::Weather)
                                           .withSubcategory(StrId::STR_MENU_SYS_TOOLS)));
  // Every file on the card, images and sidecars included. Housekeeping rather than reading, so it
  // lives here and not on Home, whose browser lists only books.
  addToMoved(systemSettings, std::move(SettingInfo::Action(StrId::STR_ALL_FILES, SettingAction::AllFiles)
                                           .withSubcategory(StrId::STR_MENU_SYS_TOOLS)));
  addToMoved(systemSettings, std::move(SettingInfo::Action(StrId::STR_CLEAR_READING_CACHE, SettingAction::ClearCache)
                                           .withSubcategory(StrId::STR_MENU_SYS_SYSTEM)));
  addToMoved(systemSettings, std::move(SettingInfo::Action(StrId::STR_SCREEN_REPAIR, SettingAction::ScreenRepair)
                                           .withSubcategory(StrId::STR_MENU_SYS_SYSTEM)));

  // A partition table with one app slot (a BOOX Picco on Onyx's stock table) has nowhere to write
  // an update but over the running app, so the System Update submenu does not exist there.
  const bool canSelfUpdate = ota_boot::idleAppPartition() != nullptr;
  if (canSelfUpdate) {
    addToMoved(systemSettings,
               std::move(SettingInfo::Separator(StrId::STR_SYSTEM_UPDATE_TYPE1).withSubmenu(StrId::STR_SYSTEM_UPDATE)));
    addToMoved(systemSettings, std::move(SettingInfo::Action(StrId::STR_CHECK_UPDATES, SettingAction::CheckForUpdates)
                                             .withSubmenu(StrId::STR_SYSTEM_UPDATE)));
    if (sawIncludeBetaUpdates) {
      addToMoved(systemSettings, std::move(includeBetaUpdatesSetting.withSubmenu(StrId::STR_SYSTEM_UPDATE)));
    }
    addToMoved(systemSettings,
               std::move(SettingInfo::Separator(StrId::STR_SYSTEM_UPDATE_TYPE2).withSubmenu(StrId::STR_SYSTEM_UPDATE)));
  }
  addToMoved(systemSettings, std::move(SettingInfo::Action(StrId::STR_READING_STATS, SettingAction::ReadingStats)
                                           .withSubcategory(StrId::STR_MENU_SYS_SYSTEM)));
  if (canSelfUpdate) {
    addToMoved(systemSettings,
               std::move(SettingInfo::Action(StrId::STR_SD_FIRMWARE_UPDATE, SettingAction::SdFirmwareUpdate)
                             .withSubmenu(StrId::STR_SYSTEM_UPDATE)));
  }
  // addToMoved(systemSettings,
  //            std::move(SettingInfo::Action(StrId::STR_SWITCH_TO_USB_DRIVE, SettingAction::SwitchToUsbDrive)
  //                          .withSubmenu(StrId::STR_SYSTEM_UPDATE)));
  addToMoved(systemSettings, std::move(SettingInfo::Action(StrId::STR_SYSTEM_INFO, SettingAction::SystemInfo)
                                           .withSubcategory(StrId::STR_MENU_SYS_SYSTEM)));
#if ENABLE_BOOT_DIAGNOSTICS_SCREEN
  // Next to System Information, which is where anyone chasing a "the power button did
  // nothing" report already looks.
  addToMoved(systemSettings, std::move(SettingInfo::Action(StrId::STR_BOOT_DIAGNOSTICS, SettingAction::BootDiagnostics)
                                           .withSubcategory(StrId::STR_MENU_SYS_SYSTEM)));
#endif  // ENABLE_BOOT_DIAGNOSTICS_SCREEN
#if ENABLE_FONT_SCALING_TEST
  // A comparison screen, not a setting: it decides whether the size ladder can ship fewer real
  // faces and scale the rest, which the coverage metrics in bench/font_main.cpp cannot settle.
  addToMoved(systemSettings, std::move(SettingInfo::Action(StrId::STR_FONT_SCALING_TEST, SettingAction::FontScalingTest)
                                           .withSubcategory(StrId::STR_MENU_SYS_SYSTEM)));
#endif  // ENABLE_FONT_SCALING_TEST

  // Each tab ends up holding exactly the rows it will show, grouped under its headings; the same
  // goes for each submenu's own rows.
  SettingInfo::groupRows(displaySettings, submenuData);
  SettingInfo::groupRows(readerSettings, submenuData);
  SettingInfo::groupRows(controlsSettings, submenuData);
  SettingInfo::groupRows(systemSettings, submenuData);
}

void SettingsActivity::onExit() {
  TabbedUiListActivity::onExit();
  // In case the theme or the UI font size was changed: here, or by the web page or a serial SET meanwhile.
  applyUiLook();
}

void SettingsActivity::enterCategory(const int categoryIndex) {
  switch (categoryIndex) {
    case 0:
      currentSettings = &displaySettings;
      break;
    case 1:
      currentSettings = &readerSettings;
      break;
    case 2:
      currentSettings = &controlsSettings;
      break;
    case 3:
      currentSettings = &systemSettings;
      break;
  }
  accordion.clear();
  settingsCount = static_cast<int>(currentSettings->size());
  if (usesAccordion()) rebuildAccordion();
  listTapActivation.reset();
}

void SettingsActivity::activateIndex(const int index) {
  if (index < 0 || index >= settingsCount) {
    return;
  }
  app.clearTapFlash();

  if (!accordion.empty() && accordion[index].index < 0) {
    RenderLock lock;
    const int category = accordion[index].category;
    expandedCategories ^= 1u << category;
    rebuildAccordion();
    const auto categoryRow = std::find_if(accordion.begin(), accordion.end(), [category](const CategoryRow& row) {
      return row.category == category && row.index < 0;
    });
    activeNav().requestSelection(static_cast<int>(categoryRow - accordion.begin()));
    requestUpdate();
    return;
  }
  const auto& setting = settingAt(index);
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
    if (SETTINGS.uiTheme == CrossPointSettings::INX) {
      expandedCategories |= static_cast<uint8_t>(1u << selectedTab());
      rebuildAccordion();
    } else {
      accordion.clear();
      enterCategory(selectedTab());
    }
    resetUi();
  }
}

void SettingsActivity::materializeListWindow() {
  windowFirst = static_cast<uint16_t>(std::max(0, std::min(activeNav().top, settingsCount)));
  windowCount = static_cast<uint16_t>(
      std::min(static_cast<size_t>(settingsCount - windowFirst), static_cast<size_t>(LIST_WINDOW_CAPACITY)));
  for (uint16_t offset = 0; offset < windowCount; ++offset) {
    const size_t index = windowFirst + offset;
    if (!accordion.empty() && accordion[index].index < 0) {
      const int group = accordion[index].category;
      windowLabels[offset] = std::string(expandedCategories & (1u << group) ? "−  " : "+  ") + I18N.get(categoryNames[group]);
      auto& row = windowItems[offset];
      row = {};
      row.label = windowLabels[offset].c_str();
      row.actionValue = static_cast<int16_t>(index);
      row.bold = true;
      continue;
    }
    const auto& setting = settingAt(index);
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
    if (!accordion.empty()) row.indent = 18;
  }
}

void SettingsActivity::buildScreen(UiScreen& screen) {
  // The tab bar sits directly under the header; the list stops above the line Base keeps for the
  // version drawChrome() gives the header.
  layoutListArea(screen, 0, 0, /*spacer=*/false, CROSSPOINT_VERSION);

  if (accordion.empty()) buildTabBar(screen);
  screen.spacer(static_cast<int16_t>(UITheme::getInstance().getMetrics().verticalSpacing));

  auto props = listProps(screen);
  if (usesAccordion()) {
    props.rowHeight = 52;
    props.rowGap = 0;
    props.rowRadius = 0;
    props.separatorPaint = fui::Paint::dither(fui::Color::DarkGray);
    props.sidePadding = 20;
    props.rowStyles = fui::defaultListRowStyles();
    props.rowStyles.normal.background = fui::Paint::none();
    props.rowStyles.selected.background = fui::Paint::solid(fui::Color::Black);
    props.rowStyles.selected.foreground = fui::Paint::solid(fui::Color::White);
    props.rowStyles.selected.radius = 0;
  }
  props.count = static_cast<uint16_t>(settingsCount);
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

int SettingsActivity::positionCount() const {
  return usesAccordion() ? listCount() : TabbedUiListActivity::positionCount();
}

int SettingsActivity::selectedPosition() const {
  return usesAccordion() ? UiListActivity::selectedPosition() : TabbedUiListActivity::selectedPosition();
}

void SettingsActivity::selectPosition(const int position) {
  if (usesAccordion()) UiListActivity::selectPosition(position);
  else TabbedUiListActivity::selectPosition(position);
}

void SettingsActivity::showPositionPage(const int position, const int topPosition) {
  if (usesAccordion()) UiListActivity::showPositionPage(position, topPosition);
  else TabbedUiListActivity::showPositionPage(position, topPosition);
}

ListWindow SettingsActivity::positionWindow() const {
  return usesAccordion() ? UiListActivity::positionWindow() : TabbedUiListActivity::positionWindow();
}

int SettingsActivity::leadPositions() const { return usesAccordion() ? 0 : TabbedUiListActivity::leadPositions(); }

bool SettingsActivity::isPositionSelectable(const int position) const {
  return usesAccordion() ? isRowSelectable(position) : TabbedUiListActivity::isPositionSelectable(position);
}

void SettingsActivity::activatePosition(const int position, const bool longPress) {
  if (usesAccordion()) UiListActivity::activatePosition(position, longPress);
  else TabbedUiListActivity::activatePosition(position, longPress);
}

void SettingsActivity::backFromPosition(const int position) {
  if (usesAccordion()) UiListActivity::backFromPosition(position);
  else TabbedUiListActivity::backFromPosition(position);
}

void SettingsActivity::switchTab(const int direction) {
  if (!usesAccordion()) TabbedUiListActivity::switchTab(direction);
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
  for (int pass = 0; activeNav().consumeRebuildNeeded() && pass < 8; ++pass) {
    renderer.clearScreen();
    drawChrome();
    renderUi();
  }
  publishListWindow();
  drawFooter();
  drawInxNavigation();

  // An owed clean is paid at the first frame after entering, returning from a child or changing tab: the debt decides
  // (RefreshPolicy.h).
  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
}
