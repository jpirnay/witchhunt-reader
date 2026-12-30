#pragma once
#include <I18n.h>

#include <array>
#include <string>
#include <vector>

#include "SettingInfo.h"
#include "activities/TabbedUiListActivity.h"

class SettingsActivity final : public TabbedUiListActivity {
  // The rows of the tab in view, from the shared list and the device-only actions. Only that tab's: all four tabs' took
  // 22 KB more of the X3's heap. One block for all of them, taken in onEnter(), so that another tab never asks for a
  // larger one.
  std::vector<SettingInfo> rows;
  // As many as the C3's fullest tab has before its submenus are taken out. A board with more grows the block once.
  static constexpr size_t ROWS_AHEAD = 32;

  static constexpr int categoryCount = 4;
  // constexpr, not `static const` with an out-of-line definition: a compile-time table has no
  // reason to occupy .data and be initialized at startup when it can sit in flash.
  static constexpr StrId categoryNames[categoryCount] = {StrId::STR_CAT_DISPLAY, StrId::STR_CAT_READER,
                                                         StrId::STR_CAT_CONTROLS, StrId::STR_CAT_SYSTEM};

  // The rows behind each of the tab's submenu rows.
  std::vector<SettingInfo::SubmenuData> submenuData;
  // The tab onEnter() opens on (a categoryNames slot), with its bar focused.
  int initialTab = 0;

  // Fills `rows` for a tab (a categoryNames slot); rows a SettingInfo::shownWhen hides are left out.
  void buildRows(int tab);
  // What each SettingInfo::shownWhen of the tab answered when the rows were built. A change that makes one answer
  // otherwise (Dark Mode set to Scheduled, or away from it) builds the rows again, the selection where it was.
  struct ShownAnswer {
    SettingInfo::ShownWhenFn fn;
    bool shown;
  };
  static constexpr size_t MAX_SHOWN_ANSWERS = 4;
  std::array<ShownAnswer, MAX_SHOWN_ANSWERS> shownAnswers{};
  size_t shownAnswerCount = 0;
  void rebuildRowsIfShownChanged();
  // A change to the theme or the UI font size shows at once, on this screen too: the fonts and metrics are applied
  // and the screen laid out again with them. `themeBefore`, `fontSizeBefore`: the values before the change.
  void applyUiLookIfChanged(uint8_t themeBefore, uint8_t fontSizeBefore);

  static constexpr size_t LIST_WINDOW_CAPACITY = 24;
  std::array<std::string, LIST_WINDOW_CAPACITY> windowLabels;
  std::array<std::string, LIST_WINDOW_CAPACITY> windowValues;
  std::array<freeink::ui::ListItem, LIST_WINDOW_CAPACITY> windowItems;
  uint16_t windowFirst = 0;
  uint16_t windowCount = 0;

  void materializeListWindow();

  // UiListActivity / TabbedUiListActivity overrides
  int listCount() const override { return static_cast<int>(rows.size()); }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  int tabCount() const override { return categoryCount; }
  const char* tabLabel(int slot) const override { return I18N.get(categoryNames[slot]); }
  [[nodiscard]] int16_t tabBarHeight() const override;
  void prepareTab(int slot) override;
  void onTabSelected(int slot) override;
  void onBackFromTabs() override;
  void homeFromList() override { onBackFromTabs(); }
  [[nodiscard]] bool isRowSelectable(int index) const override;
  void drawChrome() override;
  [[nodiscard]] const char* footerConfirmLabel() const override;
  // Overridden only to ship the frame with this screen's refresh mode; see the definition.
  void render(RenderLock&&) override;

 public:
  explicit SettingsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, const int tab = 0)
      : TabbedUiListActivity("Settings", renderer, mappedInput), initialTab(tab) {}
  void onEnter() override;
  void onExit() override;
  [[nodiscard]] HeapNeed heapToEnter() const override;
  bool releaseBuriedState() override;
};
