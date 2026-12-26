#pragma once

#include <FreeInkUI.h>

#include "components/UiFontSlots.h"

// How the app's lists and tab bars give a text that would be cut more room: first what the row or the bar has left,
// then a line of its own, and at last the smaller face. A text with room is drawn as if none of this were set.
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

}  // namespace UiTextRoom
