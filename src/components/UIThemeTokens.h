#pragma once

#include <FreeInkUIGfxRenderer.h>

#include "UITheme.h"

inline freeink::ui::ThemeTokens uiThemeTokens(const freeink::ui::GfxRendererTarget& target) {
  namespace fui = freeink::ui;
  const ThemeMetrics& metrics = UITheme::getInstance().getMetrics();

  fui::ThemeTokens tokens = fui::themeTokensForLineHeight(target.lineHeight(fui::GfxRendererTarget::FONT_BODY));
  tokens.headerHeight = static_cast<int16_t>(metrics.headerHeight);
  tokens.footerHeight = static_cast<int16_t>(metrics.buttonHintsHeight);
  tokens.listSidePadding = static_cast<int16_t>(metrics.contentSidePadding);
  tokens.listScrollWidth = static_cast<int16_t>(metrics.scrollBarWidth);
  tokens.listScrollInset = static_cast<int16_t>(metrics.scrollBarRightOffset);
  if (SETTINGS.uiTheme == CrossPointSettings::INX) {
    tokens.rowHeight = static_cast<int16_t>(metrics.menuRowHeight);
    tokens.headerHeight = static_cast<int16_t>(metrics.headerHeight);
    tokens.footerHeight = static_cast<int16_t>(metrics.buttonHintsHeight);
    tokens.listMinRowHeight = static_cast<int16_t>(metrics.listRowHeight);
    tokens.listRowPaddingY = 0;
    tokens.listTouchMinRowHeight = static_cast<int16_t>(metrics.listRowHeight);
    tokens.listTouchRowPaddingY = 0;
    tokens.listTouchRowGap = 0;
    tokens.listRowGap = 0;
    tokens.listRowRadius = 0;
    tokens.listSeparator = fui::Paint::dither(fui::Color::DarkGray);
    tokens.listSidePadding = static_cast<int16_t>(metrics.contentSidePadding);
    tokens.listInset = 0;
    tokens.listSelectionStyle = fui::SelectionStyle::InvertFill;
    tokens.listScrollWidth = static_cast<int16_t>(metrics.scrollBarWidth);
    tokens.listScrollSide = 0;
    tokens.listScrollInset = static_cast<int16_t>(metrics.scrollBarRightOffset);
    tokens.headerSidePadding = static_cast<int16_t>(metrics.contentSidePadding);
    tokens.headerUnderline = 1;
    tokens.listRow = fui::defaultListRowStyles();
    tokens.listRow.normal.background = fui::Paint::none();
    tokens.popup = fui::defaultPopupStyles();
    tokens.popup.normal.border = fui::Paint::solid(fui::Color::Black);
    tokens.popup.normal.borderWidth = 1;
    tokens.controlRadius = 0;
    tokens.sheetRadius = 0;
    tokens.capsuleRadius = 0;
  }
  return tokens;
}
