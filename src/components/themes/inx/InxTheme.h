#pragma once

#include "components/themes/lyra/LyraTheme.h"

namespace InxMetrics {
constexpr ThemeMetrics makeValues() {
  return forPanel({.batteryWidth = 16,
                   .batteryHeight = 12,
                   .topPadding = 5,
                   .batteryBarHeight = 40,
                   .headerHeight = 66,
                   .verticalSpacing = 0,
                   .contentSidePadding = 20,
                   .listRowHeight = 66,
                   .listWithSubtitleRowHeight = 66,
                   .menuRowHeight = 66,
                   .menuSpacing = 0,
                   .tabSpacing = 8,
                   .tabBarHeight = 40,
                   .scrollBarWidth = 6,
                   .scrollBarRightOffset = 2,
                   .homeTopPadding = 56,
                   .homeCoverHeight = 226,
                   .homeCoverTileHeight = 242,
                   .homeRecentBooksCount = 1,
                   .buttonHintsHeight = 40,
                   .sideButtonHintsWidth = 30,
                   .progressBarHeight = 16,
                   .progressBarMarginTop = 1,
                   .statusBarHorizontalMargin = 5,
                   .statusBarVerticalMargin = 19,
                   .keyboardKeyWidth = 31,
                   .keyboardKeyHeight = 56,
                   .keyboardKeySpacing = 0,
                   .keyboardCenteredText = false,
                   .keyboardVerticalOffset = -7,
                   .keyboardTextFieldWidthPercent = 85});
}
constexpr ThemeMetrics values = makeValues();
}  // namespace InxMetrics

class InxTheme final : public LyraTheme {
 public:
  static const uint8_t* iconForName(UIIcon icon, int size);
  void drawHeader(const GfxRenderer& renderer, Rect rect, const char* title,
                  const char* subtitle = nullptr) const override;
  void drawButtonHints(GfxRenderer& renderer, const char* btn1, const char* btn2,
                       const char* btn3, const char* btn4) const override;
  void drawSideButtonHints(GfxRenderer& renderer, const char* topBtn,
                           const char* bottomBtn) const override;
  void drawSubHeader(const GfxRenderer& renderer, Rect rect, const char* label,
                     const char* rightLabel = nullptr) const override;
  void drawList(const GfxRenderer& renderer, Rect rect, int itemCount, int selectedIndex,
                const std::function<std::string(int index)>& rowTitle,
                const std::function<std::string(int index)>& rowSubtitle,
                const std::function<UIIcon(int index)>& rowIcon,
                const std::function<std::string(int index)>& rowValue, bool highlightValue) const override;
  void drawButtonMenu(GfxRenderer& renderer, Rect rect, int buttonCount, int selectedIndex,
                      const std::function<std::string(int index)>& buttonLabel,
                      const std::function<UIIcon(int index)>& rowIcon) const override;

};
