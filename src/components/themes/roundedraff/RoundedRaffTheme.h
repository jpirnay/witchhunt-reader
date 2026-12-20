#pragma once

#include "components/themes/lyra/LyraTheme.h"

// RoundedRaff adapts CrossMux's rounded, spacious controls to Witchhunt's current theme API.
namespace RoundedRaffMetrics {
constexpr ThemeMetrics makeValues() {
  ThemeMetrics metrics = LyraMetrics::values;
  metrics.headerHeight = 70;
  metrics.verticalSpacing = 10;
  metrics.contentSidePadding = 24;
  metrics.listRowHeight = 54;
  metrics.listWithSubtitleRowHeight = 72;
  metrics.menuRowHeight = 54;
  metrics.menuSpacing = 8;
  metrics.homeTopPadding = 64;
  metrics.homeCoverHeight = 300;
  metrics.homeCoverTileHeight = 340;
  return forPanel(metrics);
}
constexpr ThemeMetrics values = makeValues();
}  // namespace RoundedRaffMetrics

class RoundedRaffTheme final : public LyraTheme {
 public:
  void drawHeader(const GfxRenderer& renderer, Rect rect, const char* title,
                  const char* subtitle = nullptr) const override;

 protected:
  bool invertsListSelection() const override { return true; }
};
