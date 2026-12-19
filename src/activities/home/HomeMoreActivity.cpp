#include "HomeMoreActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>

#include <algorithm>

#include "CrossPointSettings.h"
#include "GlobalBookmarkIndex.h"
#include "MappedInputManager.h"
#include "activities/ActivityManager.h"
#include "components/icons/inx_apps.h"
#include "components/UITheme.h"
#include "components/themes/inx/InxTheme.h"
#include "fontIds.h"

HomeMoreActivity::HomeMoreActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : MenuListActivity("HomeMore", renderer, mappedInput) {
  const HomeMenuAvailability availability{.hasBookmarks = GLOBAL_BOOKMARKS.hasAny()};
  std::vector<HomeMenuEntry> entries;
  entries.reserve(5);
  const bool inxApps = SETTINGS.uiTheme == CrossPointSettings::INX;
  if (inxApps) {
    // INX has a stable Apps destination. Populate it with every available app action, regardless
    // of the separate Home-screen placement switches used by the other WitchHunt themes.
    collectHomeMenuEntries(HomeMenuPlacement::Home, availability, entries, kHomeMenuNoLimit, 0);
    std::vector<HomeMenuEntry> remainingEntries;
    remainingEntries.reserve(5);
    collectHomeMenuEntries(HomeMenuPlacement::More, availability, remainingEntries, kHomeMenuNoLimit, 0);
    entries.insert(entries.end(), remainingEntries.begin(), remainingEntries.end());
    entries.erase(std::remove_if(entries.begin(), entries.end(), [](const HomeMenuEntry& entry) {
                    return entry.action == HomeMenuAction::Settings || entry.action == HomeMenuAction::More;
                  }),
                  entries.end());
  } else {
    // What the theme shows on Home itself is not offered here again.
    collectHomeMenuEntries(HomeMenuPlacement::More, availability, entries, GUI.homeMenuCapacity(),
                           GUI.homeShownDestinations(renderer, UITheme::getContentRect(renderer, true, false)));
  }

  menuItems.reserve(entries.size());
  actions.reserve(entries.size());
  appIcons.reserve(entries.size());
  for (const HomeMenuEntry& entry : entries) {
    menuItems.push_back(SettingInfo::Action(entry.label, SettingAction::None));
    actions.push_back(entry.action);
    appIcons.push_back(entry.icon);
  }
}

bool HomeMoreActivity::inxAppsGrid() const {
  return SETTINGS.uiTheme == CrossPointSettings::INX && SETTINGS.inxAppsLayout == 0;
}

Rect HomeMoreActivity::inxAppsContentRect() const {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect content = listContentRect();
  const int top = content.y + metrics.topPadding + metrics.headerHeight + metrics.verticalSpacing;
  return Rect{content.x, top, content.width,
              std::max(0, content.y + content.height - top - metrics.verticalSpacing)};
}

ListWindow HomeMoreActivity::positionWindow() const {
  if (!inxAppsGrid()) return UiListActivity::positionWindow();
  constexpr int pageSize = 12;
  const int count = listCount();
  if (count <= 0) return {};
  const int selected = std::clamp(nav.selected.load(), 0, count - 1);
  const int top = selected / pageSize * pageSize;
  return {top, std::min(pageSize, count - top)};
}

void HomeMoreActivity::showPositionPage(const int position, const int) {
  if (!inxAppsGrid()) {
    UiListActivity::showPositionPage(position, 0);
    return;
  }
  if (position < 0 || position >= listCount()) return;
  UiListActivity::showPositionPage(position, position / 12 * 12);
}

bool HomeMoreActivity::handleCustomInput() {
  if (!inxAppsGrid() || !mappedInput.hasTouch()) return false;
  int x = 0;
  int y = 0;
  const auto orientation = static_cast<touchtransform::Orientation>(renderer.getOrientation());
  if (!mappedInput.wasScreenTappedIn(orientation, x, y)) return false;
  const Rect content = inxAppsContentRect();
  if (x < content.x || y < content.y || x >= content.x + content.width || y >= content.y + content.height) return false;
  constexpr int columns = 3;
  constexpr int rows = 4;
  const int column = std::min(columns - 1, (x - content.x) * columns / std::max(1, content.width));
  const int row = std::min(rows - 1, (y - content.y) * rows / std::max(1, content.height));
  const int index = positionWindow().top + row * columns + column;
  if (index >= 0 && index < listCount()) {
    const auto result = listTapActivation.applyPreference(
        index, selectListRow(index),
        SETTINGS.touchListActivation == CrossPointSettings::TOUCH_LIST_ACTIVATE_IMMEDIATELY);
    if (result == ListRowTap::Result::Selected) {
      moveSelectionTo(index);
    } else if (result == ListRowTap::Result::Activate) {
      moveSelectionTo(index);
      onActionSelected(index);
    }
  }
  return true;
}

void HomeMoreActivity::drawInxAppsGrid() {
  constexpr int columns = 3;
  constexpr int rows = 4;
  constexpr int pageSize = columns * rows;
  const Rect content = inxAppsContentRect();
  const int count = listCount();
  const int selected = count > 0 ? std::clamp(nav.selected.load(), 0, count - 1) : 0;
  const int first = count > 0 ? selected / pageSize * pageSize : 0;
  nav.top = first;
  nav.visibleRows = pageSize;
  const int cellWidth = content.width / columns;
  const int cellHeight = content.height / rows;
  for (int slot = 0; slot < pageSize && first + slot < count; ++slot) {
    const int index = first + slot;
    const int x = content.x + slot % columns * cellWidth;
    const int y = content.y + slot / columns * cellHeight;
    const bool isSelected = index == selected;
    const int iconSize = 32;
    const int iconX = x + (cellWidth - iconSize) / 2;
    const int iconY = y + std::max(4, (cellHeight - iconSize - renderer.getLineHeight(UI_10_FONT_ID) - 8) / 2);
    if (isSelected) renderer.fillRect(x + 3, y + 3, cellWidth - 6, cellHeight - 6, true);
    if (InxAppIcons::get(appIcons[index])) {
      InxAppIcons::draw(renderer, appIcons[index], iconX, iconY, 1, isSelected);
    } else if (const uint8_t* icon = InxTheme::iconForName(appIcons[index], iconSize)) {
      if (isSelected) renderer.drawIconInverted(icon, iconX, iconY, iconSize, iconSize);
      else renderer.drawIcon(icon, iconX, iconY, iconSize, iconSize);
    }
    const auto label = renderer.truncatedText(UI_10_FONT_ID, I18N.get(menuItems[index].nameId), cellWidth - 12);
    const int labelWidth = renderer.getTextWidth(UI_10_FONT_ID, label.c_str());
    renderer.drawText(UI_10_FONT_ID, x + (cellWidth - labelWidth) / 2,
                      iconY + iconSize + 6, label.c_str(), !isSelected);
  }
  if (count > pageSize) {
    const int trackX = content.x + content.width - 3;
    const int thumbHeight = std::max(10, content.height * pageSize / count);
    const int pages = (count + pageSize - 1) / pageSize;
    const int page = first / pageSize;
    const int thumbY = content.y + (content.height - thumbHeight) * page / std::max(1, pages - 1);
    renderer.fillRect(trackX, content.y, 2, content.height, false);
    renderer.fillRect(trackX, thumbY, 2, thumbHeight, true);
  }
}

void HomeMoreActivity::onActionSelected(const int index) {
  if (index < 0 || index >= static_cast<int>(actions.size())) return;
  activityManager.goToHomeMenuAction(actions[index]);
}

void HomeMoreActivity::render(RenderLock&&) {
  renderer.clearScreen();

  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect contentRect = listContentRect();

  GUI.drawHeader(renderer, listHeaderRect(),
                 SETTINGS.uiTheme == CrossPointSettings::INX ? tr(STR_APPS_TITLE) : tr(STR_MORE));

  const int contentTop = contentRect.y + metrics.topPadding + metrics.headerHeight + metrics.verticalSpacing;
  const int contentHeight = contentRect.y + contentRect.height - contentTop - metrics.verticalSpacing * 2;
  if (inxAppsGrid()) {
    drawInxAppsGrid();
  } else {
    drawMenuList(Rect{contentRect.x, contentTop, contentRect.width, contentHeight});
  }

  drawListHints();
  drawInxNavigation();

  renderer.displayBuffer();
}
