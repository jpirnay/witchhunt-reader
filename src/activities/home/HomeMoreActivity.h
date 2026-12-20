#pragma once

#include <vector>

#include "../MenuListActivity.h"
#include "HomeMenu.h"
#include "components/themes/BaseTheme.h"

// The home screen's "More" entry: the destinations the user moved off the home screen in
// Settings > Display > Home screen. Replaces Home rather than stacking on it, like every other
// home entry, so Home's cover work is torn down first; Back returns through the ReturnHint Home
// set, which re-focuses the More row.
class HomeMoreActivity final : public MenuListActivity {
 public:
  InxNavigation::Tab inxTab() const override { return InxNavigation::Tab::Apps; }
  HomeMoreActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);

  void render(RenderLock&&) override;

 private:
  // Parallel to menuItems: the destination each row opens.
  std::vector<HomeMenuAction> actions;
  std::vector<UIIcon> appIcons;

  bool handleCustomInput() override;
  [[nodiscard]] ListWindow positionWindow() const override;
  void showPositionPage(int position, int topPosition) override;
  bool inxAppsGrid() const;
  Rect inxAppsContentRect() const;
  void drawInxAppsGrid();

  void onActionSelected(int index) override;
};
