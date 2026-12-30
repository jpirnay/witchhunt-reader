#pragma once
#include <I18n.h>

#include <functional>
#include <vector>

#include "SettingInfo.h"
#include "activities/MenuListActivity.h"

// Displays a flat list of SettingInfo items launched from a SettingsActivity submenu entry.
// Supports subcategory separators (withSubcategory) exactly as the parent settings tabs do.
class SettingsSubmenuActivity final : public MenuListActivity {
  StrId titleId;
  // The rows the screen below keeps for this submenu; onEnter() copies them, once heapToEnter() has found room.
  const std::vector<SettingInfo>& rows;
  std::function<std::string(const SettingInfo&)> itemValueStringOverride;
  bool persistSettingsOnChange = true;

  // MenuListActivity overrides
  void toggleCurrentItem() override;
  void onActionSelected(int index) override;
  void onSettingToggled(int index) override;
  std::string getItemValueString(int index) const override;
  // A row changed: the settings that depend on it follow, and the file is saved (when this submenu saves at all).
  void persistChange();

 public:
  explicit SettingsSubmenuActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, StrId titleId,
                                   const std::vector<SettingInfo>& rows,
                                   std::function<std::string(const SettingInfo&)> itemValueStringOverride = {},
                                   bool persistSettingsOnChange = true)
      : MenuListActivity("SettingsSubmenu", renderer, mappedInput),
        titleId(titleId),
        rows(rows),
        itemValueStringOverride(std::move(itemValueStringOverride)),
        persistSettingsOnChange(persistSettingsOnChange) {}

  void onEnter() override;
  [[nodiscard]] HeapNeed heapToEnter() const override;
  void render(RenderLock&&) override;
  bool releaseBuriedState() override {
    std::vector<SettingInfo>().swap(menuItems);  // a copy of the submenu's rows
    return true;
  }
};
