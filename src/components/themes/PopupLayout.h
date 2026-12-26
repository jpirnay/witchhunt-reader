#pragma once

#include <algorithm>
#include <string>

#include "components/themes/BodyText.h"

// Where a theme's message box (BaseTheme::drawPopup) and its lines go. Templates over the renderer, as BodyText's: a
// host test lays the box out in the device's faces without one (test/body_text).
namespace PopupLayout {

// What a theme fixes: how far down the box starts, the room around its text, and the frame drawn around the box.
struct Look {
  int y;
  int marginX;
  int marginY;
  int frame;
};
inline constexpr Look CLASSIC{60, 15, 15, 2};
inline constexpr Look LYRA{132, 16, 12, 2};

// A message too wide for one line wraps to this many lines, or as many as the screen has room for below look.y (the
// Murphy held sideways ends at 240), and goes down a face where that is not enough.
inline constexpr int MAX_LINES = 4;

struct Box {
  BodyText::Fitted text;  // never without a line
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;
};

// The box of `message`, as wide as its longest line and centred.
template <typename Renderer, typename FontStyle>
Box layOut(const Renderer& renderer, const char* message, const Look& look, const FontStyle fontStyle) {
  Box box;
  const int textWidth = renderer.getScreenWidth() - 2 * (look.marginX + look.frame);
  const int room = renderer.getScreenHeight() - look.y - 2 * look.marginY - look.frame;
  box.text = BodyText::fit(renderer, message, UI_12_FONT_ID, fontStyle, textWidth,
                           std::min(room, MAX_LINES * renderer.getLineHeight(UI_12_FONT_ID)));
  if (box.text.lines.empty()) box.text = {UI_12_FONT_ID, {std::string()}};  // an empty message keeps its one line
  int widest = 0;
  for (const std::string& line : box.text.lines) {
    widest = std::max(widest, renderer.getTextWidth(box.text.fontId, line.c_str(), fontStyle));
  }
  box.width = widest + 2 * look.marginX;
  box.height = BodyText::heightOf(renderer, box.text) + 2 * look.marginY;
  box.x = (renderer.getScreenWidth() - box.width) / 2;
  box.y = look.y;
  return box;
}

}  // namespace PopupLayout
