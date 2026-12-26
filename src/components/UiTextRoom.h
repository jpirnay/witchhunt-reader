#pragma once

#include <FreeInkUI.h>

#include <initializer_list>

#include "components/UiFontSlots.h"

// How the app's lists, tab bars and buttons give a text that would be cut more room: first what the row or the bar has
// left, then a line of its own, and at last the smaller face. A text with room is drawn as if none of this were set.
namespace UiTextRoom {

// A row of up to two lines of label and three of explanation.
inline void giveRows(freeink::ui::ListProps& props, const freeink::ui::ThemeTokens& theme) {
  props.labelText = theme.bodyText;
  props.labelText.maxLines = 2;
  props.subtitleText = theme.smallText;
  props.subtitleText.maxLines = 3;
  props.valueBelowLabel = true;
  props.fitFont = FONT_SLOT_FIT;
}

// `compact`: on a small panel four tabs share 60 px each, where a body-size "Controls" does not fit.
inline void giveTabs(freeink::ui::TabBarProps& props, const freeink::ui::ThemeTokens& theme, const bool compact) {
  props.text = compact ? theme.smallText : theme.bodyText;
  props.layout = freeink::ui::TabBarLayout::FairWidth;
  props.fitFont = FONT_SLOT_FIT;
}

// The first of `fonts` that has `text` in `width`, the last where none has.
inline freeink::ui::FontId fitFont(const freeink::ui::DrawTarget& target, const char* text,
                                   const freeink::ui::TextStyle& style, const int width,
                                   const std::initializer_list<freeink::ui::FontId> fonts) {
  for (const freeink::ui::FontId font : fonts) {
    if (!text || target.measureText(font, text, style).width <= width) return font;
  }
  return *(fonts.end() - 1);
}

// Gives `style` the first of `fonts` that has `text` whole in `room`: on one line, or on two where it is high enough.
// The last, on as many lines as there is room for, where none has.
inline void fitLabel(const freeink::ui::DrawTarget& target, const char* text, freeink::ui::TextStyle& style,
                     const freeink::ui::Size room, const std::initializer_list<freeink::ui::FontId> fonts) {
  for (const freeink::ui::FontId font : fonts) {
    style.font = font;
    const uint8_t most = 2 * target.lineHeight(font) <= room.height ? 2 : 1;
    for (style.maxLines = 1; style.maxLines <= most; ++style.maxLines) {
      bool whole = true;
      if (text) freeink::ui::measureWrappedText(target, text, style, room.width, &whole);
      if (whole) return;
    }
    style.maxLines = most;
  }
}

}  // namespace UiTextRoom
