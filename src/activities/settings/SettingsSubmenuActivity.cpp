#include "SettingsSubmenuActivity.h"

#include <GfxRenderer.h>
#include <HalDisplay.h>
#include <I18n.h>

#include "CrossPointSettings.h"
#include "MappedInputManager.h"
#include "SettingActionDispatch.h"
#include "components/UITheme.h"
#include "fontIds.h"

void SettingsSubmenuActivity::onEnter() {
  menuItems = rows;
  MenuListActivity::onEnter();
}

ScreenMemory::HeapNeed SettingsSubmenuActivity::heapToEnter() const { return SettingInfo::heapOfRows(rows); }

void SettingsSubmenuActivity::onActionSelected(int index) {
  const auto& setting = menuItems[index];
  if (setting.isSeparator) return;

  if (setting.type == SettingType::ACTION) {
    if (tryOpenSliderFor(setting.action, [this] { requestUpdate(); })) {
      return;
    }

    auto activity = createActivityForAction(setting.action, renderer, mappedInput);
    if (activity) {
      const bool usedWifi = activity->usesWifi();
      startActivityForResult(std::move(activity), [this, usedWifi](const ActivityResult&) {
        CrossPointSettings::normalizeDependentSettings(SETTINGS);
        SETTINGS.saveToFile();
        if (usedWifi) endRadioLeftOnBySettingAction();
        requestUpdate();
      });
      return;
    }

    // Submenu items with no associated SettingAction still need to be routed through
    // the parent activity by nameId.
    setResult(MenuResult{-1, static_cast<int>(setting.nameId)});
    finish();
    return;
  }

  onSettingToggled(index);
}

std::string SettingsSubmenuActivity::getItemValueString(int index) const {
  const auto& item = menuItems[index];
  if (item.type == SettingType::ACTION && item.action != SettingAction::Submenu) {
    return item.stringGetter ? item.getDisplayValue() : std::string{};
  }
  if (itemValueStringOverride) {
    return itemValueStringOverride(item);
  }
  return MenuListActivity::getItemValueString(index);
}

void SettingsSubmenuActivity::toggleCurrentItem() {
  if (selectedIndex < 0 || selectedIndex >= static_cast<int>(menuItems.size())) return;
  const auto& setting = menuItems[selectedIndex];
  if (setting.isSeparator) return;

  if (setting.usesSelectorActivity) {
    auto selector = createSelectorActivity(setting, renderer, mappedInput);
    if (selector) {
      startActivityForResult(std::move(selector), [this](const ActivityResult&) {
        persistChange();
        requestUpdate();
      });
    }
    return;
  }

  MenuListActivity::toggleCurrentItem();
}

void SettingsSubmenuActivity::onSettingToggled(int /*index*/) { persistChange(); }

void SettingsSubmenuActivity::persistChange() {
  if (!persistSettingsOnChange) return;
  // As the Settings screen does: the button and gesture rows live in these submenus, and taking the last key off
  // Confirm can end Touch Lock (normalizeDependentSettings()).
  CrossPointSettings::normalizeDependentSettings(SETTINGS);
  SETTINGS.saveToFile();
}

void SettingsSubmenuActivity::render(RenderLock&&) {
  renderer.clearScreen();

  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect contentRect = listContentRect();

  GUI.drawHeader(renderer, listHeaderRect(), I18N.get(titleId));

  const int contentTop = contentRect.y + metrics.topPadding + metrics.headerHeight + metrics.verticalSpacing;
  const int contentHeight = contentRect.y + contentRect.height - contentTop - metrics.verticalSpacing;
  drawMenuList(Rect{contentRect.x, contentTop, contentRect.width, contentHeight});

  drawListHints();

  // An owed clean is paid at the first frame after entering or returning from a child: the debt decides
  // (RefreshPolicy.h).
  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
}
