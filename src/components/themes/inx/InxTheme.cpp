#include "InxNavigation.h"
#include "InxTheme.h"

#include <BoardConfig.h>
#include <GfxRenderer.h>
#include <HalClock.h>

#include <algorithm>

#include "SerialTestApi.h"
#include "components/icons/inx_apps.h"
#include "components/icons/inx_tabs.h"
#include "components/UITheme.h"
#include "components/themes/ListTouchBand.h"
#include "components/themes/TapTargets.h"
#include "components/themes/inx/InxGridGeometry.h"
#include "components/icons/book.h"
#include "components/icons/book24.h"
#include "components/icons/ellipsis.h"
#include "components/icons/file24.h"
#include "components/icons/folder.h"
#include "components/icons/folder24.h"
#include "components/icons/image24.h"
#include "components/icons/library.h"
#include "components/icons/recent.h"
#include "components/icons/settings2.h"
#include "components/icons/stats.h"
#include "components/icons/text24.h"
#include "components/icons/transfer.h"
#include "components/icons/weather24.h"
#include "components/icons/weather32.h"
#include "fontIds.h"

namespace {
constexpr int kIconGap = 10;
constexpr int kRowPadding = 20;
constexpr int kMaxValueWidth = 200;

void drawDottedSeparator(const GfxRenderer& renderer, const int x, const int y, const int width) {
  for (int px = x; px < x + width; px += 3) renderer.drawPixel(px, y, true);
}
}  // namespace

const uint8_t* InxTheme::iconForName(const UIIcon icon, const int size) {
  if (size == 24) {
    switch (icon) {
      case Folder: return Folder24Icon;
      case Text: return Text24Icon;
      case Image: return Image24Icon;
      case Book: return Book24Icon;
      case File: return File24Icon;
      case Weather: return Weather24Icon;
      default: return nullptr;
    }
  }
  if (size == 32) {
    switch (icon) {
      case Folder: return FolderIcon;
      case Book: return BookIcon;
      case Recent: return RecentIcon;
      case Stats: return StatsIcon;
      case Ellipsis: return EllipsisIcon;
      case Settings: return Settings2Icon;
      case Transfer: return TransferIcon;
      case Library: return LibraryIcon;
      case Weather: return Weather32Icon;
      default: return nullptr;
    }
  }
  return nullptr;
}

void InxTheme::drawHeader(const GfxRenderer& renderer, const Rect rect, const char* title,
                          const char* subtitle) const {
  renderer.fillRect(rect.x, rect.y, rect.width, rect.height, false);
  const bool showBatteryPercentage =
      SETTINGS.hideBatteryPercentage != CrossPointSettings::HIDE_BATTERY_PERCENTAGE::HIDE_ALWAYS;
  const int batteryX = rect.x + rect.width - InxMetrics::values.contentSidePadding - InxMetrics::values.batteryWidth;
  drawBatteryRight(renderer,
                   Rect{batteryX, rect.y + 2, InxMetrics::values.batteryWidth, InxMetrics::values.batteryHeight},
                   showBatteryPercentage);
  if (SETTINGS.useClock) {
    char clock[16];
    HalClock::formatTime(clock, sizeof(clock), !SETTINGS.clockFormat12h);
    renderer.drawText(SMALL_FONT_ID, rect.x + InxMetrics::values.contentSidePadding, rect.y + 2, clock);
  }

  constexpr int titleFont = UI_12_FONT_ID;
  const int titleY = rect.y + renderer.getLineHeight(SMALL_FONT_ID) + 4;
  const int padding = InxMetrics::values.contentSidePadding;
  int titleRight = batteryX - padding;
  if (subtitle && *subtitle) {
    const int subtitleWidth = std::max(0, std::min(renderer.getTextWidth(SMALL_FONT_ID, subtitle),
                                                   rect.width / 2 - padding));
    titleRight -= subtitleWidth + kIconGap;
    if (subtitleWidth > 0) {
      const std::string clippedSubtitle = renderer.truncatedText(SMALL_FONT_ID, subtitle, subtitleWidth);
      renderer.drawText(SMALL_FONT_ID, titleRight + kIconGap,
                        titleY + std::max(0, (renderer.getLineHeight(titleFont) -
                                               renderer.getLineHeight(SMALL_FONT_ID)) / 2),
                        clippedSubtitle.c_str());
    }
  }
  if (title && *title && titleRight > rect.x + padding) {
    renderer.drawText(titleFont, rect.x + padding, titleY,
                      renderer.truncatedText(titleFont, title, titleRight - rect.x - padding,
                                             EpdFontFamily::BOLD).c_str(),
                      true, EpdFontFamily::BOLD);
  }
  renderer.drawLine(rect.x, rect.y + rect.height - 1, rect.x + rect.width - 1,
                    rect.y + rect.height - 1, true);
}

void InxTheme::drawSubHeader(const GfxRenderer& renderer, const Rect rect, const char* label,
                             const char* rightLabel) const {
  BaseTheme::drawSubHeader(renderer, rect, label, rightLabel);
  renderer.drawLine(rect.x, rect.y + rect.height - 1, rect.x + rect.width - 1,
                    rect.y + rect.height - 1, false);
  drawDottedSeparator(renderer, rect.x, rect.y + rect.height - 1, rect.width);
}

void InxTheme::drawButtonHints(GfxRenderer& renderer, const char* btn1, const char* btn2,
                               const char* btn3, const char* btn4) const {
  BaseTheme::drawButtonHints(renderer, btn1, btn2, btn3, btn4);
}

void InxTheme::drawSideButtonHints(GfxRenderer& renderer, const char* topBtn,
                                   const char* bottomBtn) const {
  LyraTheme::drawSideButtonHints(renderer, topBtn, bottomBtn);
}

void InxTheme::drawList(const GfxRenderer& renderer, const Rect rect, const int itemCount,
                        const int selectedIndex, const std::function<std::string(int)>& rowTitle,
                        const std::function<std::string(int)>& rowSubtitle,
                        const std::function<UIIcon(int)>& rowIcon,
                        const std::function<std::string(int)>& rowValue, const bool) const {
  const ThemeMetrics& metrics = UITheme::getInstance().getMetrics();
  const int rowHeight = rowSubtitle ? metrics.listWithSubtitleRowHeight : metrics.listRowHeight;
  const int pageItems = std::min(ListTouchBand::kMaxRows, rect.height / std::max(1, rowHeight));
  if (pageItems <= 0 || itemCount <= 0 || !rowTitle) {
    ListTouchBand::invalidate();
    return;
  }
  const int pageStart = std::clamp(selectedIndex, 0, itemCount - 1) / pageItems * pageItems;
  const int pageEnd = std::min(itemCount, pageStart + pageItems);
  const bool scrolling = itemCount > pageItems;
  const int right = rect.x + rect.width - (scrolling ? metrics.scrollBarWidth + 4 : 0);
  ListTouchBand::Builder touchBand;
  touchBand.begin(rect.x, rect.width, pageStart);
  for (int index = pageStart; index < pageEnd; ++index) {
    const int y = rect.y + (index - pageStart) * rowHeight;
    std::string title = rowTitle(index);
    const bool heading = UITheme::isSeparatorTitle(title);
    const bool selected = index == selectedIndex && !heading;
    touchBand.addRow(y, rowHeight, !heading);
    if (selected) {
      renderer.fillRect(rect.x, y, rect.width, rowHeight, true);
      SerialTestApi::noteSelection(index, title.c_str());
    }
    if (heading) title = UITheme::stripSeparatorTitle(title);
    int x = rect.x + kRowPadding;
    if (rowIcon && !heading) {
      const int size = rowSubtitle ? 32 : 24;
      if (InxAppIcons::get(rowIcon(index))) {
        InxAppIcons::draw(renderer, rowIcon(index), x, y + (rowHeight - InxAppIcons::size) / 2, 1, selected);
        x += InxAppIcons::size + kIconGap;
      } else if (const uint8_t* icon = iconForName(rowIcon(index), size)) {
        if (selected) renderer.drawIconInverted(icon, x, y + (rowHeight - size) / 2, size, size);
        else renderer.drawIcon(icon, x, y + (rowHeight - size) / 2, size, size);
        x += size + kIconGap;
      }
    }
    const int valueRight = right - kRowPadding;
    std::string value;
    int valueWidth = 0;
    if (rowValue && !heading) {
      value = renderer.truncatedText(UI_10_FONT_ID, rowValue(index).c_str(), std::min(kMaxValueWidth, rect.width / 2));
      if (!value.empty()) valueWidth = renderer.getTextWidth(UI_10_FONT_ID, value.c_str()) + kIconGap;
    }
    const int width = std::max(1, valueRight - x - valueWidth);
    const auto style = heading ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR;
    const int font = heading ? UI_12_FONT_ID : UI_10_FONT_ID;
    const int titleHeight = renderer.getLineHeight(font);
    const int subtitleHeight = rowSubtitle && !heading ? renderer.getLineHeight(SMALL_FONT_ID) : 0;
    const int top = y + std::max(0, (rowHeight - titleHeight - subtitleHeight) / 2);
    renderer.drawText(font, x, top, renderer.truncatedText(font, title.c_str(), width, style).c_str(), !selected, style);
    if (subtitleHeight > 0) {
      const auto subtitle = renderer.truncatedText(SMALL_FONT_ID, rowSubtitle(index).c_str(), width);
      renderer.drawText(SMALL_FONT_ID, x, top + titleHeight, subtitle.c_str(), !selected);
    }
    if (!value.empty()) {
      renderer.drawText(UI_10_FONT_ID, valueRight - valueWidth + kIconGap,
                        y + (rowHeight - renderer.getLineHeight(UI_10_FONT_ID)) / 2, value.c_str(), !selected);
    }
    drawDottedSeparator(renderer, rect.x, y + rowHeight - 1, rect.width);
  }
  touchBand.commit();
  if (scrolling) {
    const int height = std::max(8, rect.height * pageItems / itemCount);
    const int lastPage = (itemCount - 1) / pageItems;
    const int y = rect.y + (rect.height - height) * (pageStart / pageItems) / lastPage;
    renderer.fillRect(right + 2, y, metrics.scrollBarWidth, height, true);
  }
}

void InxTheme::drawButtonMenu(GfxRenderer& renderer, const Rect rect, const int buttonCount, const int selectedIndex,
                              const std::function<std::string(int)>& buttonLabel,
                              const std::function<UIIcon(int)>& rowIcon) const {
  TapTargets::Recorder::Builder targets;
  const int rowHeight = std::max(1, UITheme::getInstance().getMetrics().menuRowHeight);
  const int pageItems = std::max(1, rect.height / rowHeight);
  const int pageStart = buttonCount > 0 ? std::clamp(selectedIndex, 0, buttonCount - 1) / pageItems * pageItems : 0;
  const int pageEnd = std::min(buttonCount, pageStart + pageItems);
  for (int i = pageStart; i < pageEnd; ++i) {
    const int y = rect.y + (i - pageStart) * rowHeight;
    targets.add(rect.x, y, rect.width, rowHeight, i);
    const bool selected = i == selectedIndex;
    if (selected) renderer.fillRect(rect.x, y, rect.width, rowHeight, true);
    int x = rect.x + kRowPadding;
    if (rowIcon) {
      const UIIcon iconType = rowIcon(i);
      if (InxAppIcons::get(iconType)) {
        InxAppIcons::draw(renderer, iconType, x, y + (rowHeight - InxAppIcons::size) / 2, 1, selected);
        x += InxAppIcons::size + kIconGap;
      } else if (const uint8_t* icon = iconForName(iconType, 32)) {
        if (selected) renderer.drawIconInverted(icon, x, y + (rowHeight - 32) / 2, 32, 32);
        else renderer.drawIcon(icon, x, y + (rowHeight - 32) / 2, 32, 32);
        x += 32 + kIconGap;
      }
    }
    const auto label = renderer.truncatedText(UI_12_FONT_ID, buttonLabel(i).c_str(), rect.x + rect.width - x - kRowPadding);
    renderer.drawText(UI_12_FONT_ID, x, y + (rowHeight - renderer.getLineHeight(UI_12_FONT_ID)) / 2,
                      label.c_str(), !selected);
    drawDottedSeparator(renderer, rect.x, y + rowHeight - 1, rect.width);
  }
  TapTargets::homeMenu().record(targets);
}

namespace InxNavigation {
Rect bar(const GfxRenderer& renderer) {
  return Rect{0, SETTINGS.inxTabsAtTop ? 0 : renderer.getScreenHeight() - height, renderer.getScreenWidth(), height};
}
Rect cell(Rect rect, int index) {
  const int left = rect.width * index / count;
  const int right = rect.width * (index + 1) / count;
  return Rect{rect.x + left + 3, rect.y, right - left - 6, rect.height};
}
Tab hit(Rect rect, int x, int y) {
  if (y < rect.y || y >= rect.y + rect.height) return Tab::None;

  // The inset belongs to the icon drawing bounds, not the tab's hit area. The whole
  // equal-width segment is one target, including the small visual gutter around its icon.
  const int index = tabIndexAt(rect.x, rect.width, x);
  return index < 0 ? Tab::None : static_cast<Tab>(index);
}
void draw(const GfxRenderer& renderer, Rect rect, Tab active) {
  const uint8_t* icons[] = {InxRecentTabIcon, InxLibraryTabIcon, InxAppsTabIcon, InxSettingsTabIcon, InxStatisticsTabIcon};
  renderer.fillRect(rect.x, rect.y, rect.width, rect.height, false);
  for (int i = 0; i < count; ++i) {
    const Rect bounds = cell(rect, i);
    const int x = bounds.x + (bounds.width - 38) / 2;
    const int y = rect.y + std::max(0, SETTINGS.inxTabsAtTop ? (rect.height - 38) / 2 : rect.height - 38 - 6);
    for (int row = 0; row < 38; ++row) {
      for (int col = 0; col < 38; ++col) {
        if ((icons[i][row * 5 + col / 8] & (0x80 >> (col % 8))) == 0) renderer.drawPixel(x + col, y + row, true);
      }
    }
    if (static_cast<Tab>(i) == active) renderer.fillRect(x, SETTINGS.inxTabsAtTop ? rect.y + rect.height - 5 : rect.y, 38, 5);
  }
  if (SETTINGS.inxTabsAtTop) renderer.fillRect(rect.x, rect.y + rect.height - 1, rect.width, 1, true);
}
}  // namespace InxNavigation
