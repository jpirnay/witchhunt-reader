#pragma once

#include <algorithm>
#include <string>
#include <vector>

#include "fontIds.h"

// The texts a screen writes into its own body: a status, a hint, an error, a label with its value.
//
// Their length is not known: a translation runs well past the English, and the narrowest panel is half as wide as
// the one most screens were drawn on. Each screen had its own answer, a line cap picked by eye or a single line cut
// at the edges, and each was too small for some language. Here the room decides: a text wraps between the margins,
// goes down a face when it is too tall, and only then loses its end.
//
// Screens call BaseTheme::drawBodyText() and its siblings. These are templates over the renderer, so a host test
// draws the same lines in the device's faces without one (test/body_text).
namespace BodyText {

struct Style {
  int fontId = UI_10_FONT_ID;
  bool bold = false;
  bool centered = true;
};

struct Fitted {
  int fontId = UI_10_FONT_ID;
  std::vector<std::string> lines;
  bool whole = true;  // false: the last line ends in an ellipsis
};

// The next face down, or the same one for the smallest and for a face that does not grow with the UI (UiFontScale.h).
constexpr int smallerFace(const int fontId) {
  switch (fontId) {
    case UI_12_FONT_ID:
      return UI_10_FONT_ID;
    case UI_10_FONT_ID:
      return SMALL_FONT_ID;
    default:
      return fontId;
  }
}

template <typename Renderer>
int heightOf(const Renderer& renderer, const Fitted& text) {
  return static_cast<int>(text.lines.size()) * renderer.getLineHeight(text.fontId);
}

// `text` in at most `height` of `width`: in the style's face, else in the first smaller one that takes all of it, else
// cut in the smallest. One line at least, however low the room.
template <typename Renderer, typename FontStyle>
Fitted fit(const Renderer& renderer, const char* text, int fontId, const FontStyle fontStyle, const int width,
           const int height) {
  Fitted fitted;
  if (!text || !*text) return fitted;
  for (;;) {
    fitted.fontId = fontId;
    const int maxLines = std::max(1, height / std::max(1, renderer.getLineHeight(fontId)));
    fitted.lines = renderer.wrappedText(fontId, text, std::max(1, width), maxLines, fontStyle, &fitted.whole);
    const int smaller = smallerFace(fontId);
    if (fitted.whole || smaller == fontId) return fitted;
    fontId = smaller;
  }
}

// `text` on one line in this face, cut to `width`.
template <typename Renderer, typename FontStyle>
Fitted cutLine(const Renderer& renderer, const char* text, const int fontId, const FontStyle fontStyle,
               const int width) {
  Fitted fitted;
  fitted.fontId = fontId;
  if (!text || !*text) return fitted;
  fitted.whole = renderer.getTextWidth(fontId, text, fontStyle) <= width;
  fitted.lines.push_back(renderer.truncatedText(fontId, text, width, fontStyle));
  return fitted;
}

// `text` on one line in the first face that takes it, whatever room a smaller face leaves for a second.
template <typename Renderer, typename FontStyle>
Fitted fitLine(const Renderer& renderer, const char* text, int fontId, const FontStyle fontStyle, const int width) {
  while (smallerFace(fontId) != fontId && renderer.getTextWidth(fontId, text, fontStyle) > width) {
    fontId = smallerFace(fontId);
  }
  return cutLine(renderer, text, fontId, fontStyle, width);
}

// A header's title and the small text at the other end of its line, in `width` together. Where that is too little the
// wider one is cut, or both to half. A title about to be cut goes down a face first; one that is not keeps its own,
// and its header looks as it always has.
struct Header {
  Fitted title;
  Fitted subtitle;
};
template <typename Renderer, typename FontStyle>
Header fitHeader(const Renderer& renderer, const char* title, int titleFontId, const FontStyle titleStyle,
                 const char* subtitle, const int subtitleFontId, const FontStyle subtitleStyle, const int width) {
  const int subtitleNeeds = subtitle ? renderer.getTextWidth(subtitleFontId, subtitle, subtitleStyle) : 0;
  for (;;) {
    const int titleNeeds = title ? renderer.getTextWidth(titleFontId, title, titleStyle) : 0;
    int titleWidth = titleNeeds;
    int subtitleWidth = subtitleNeeds;
    if (titleNeeds + subtitleNeeds > width) {
      if (titleNeeds > width / 2 && subtitleNeeds > width / 2) {
        titleWidth = subtitleWidth = width / 2;
      } else if (titleNeeds > subtitleNeeds) {
        titleWidth = width - subtitleNeeds;
      } else {
        subtitleWidth = width - titleNeeds;
      }
    }
    if (titleWidth == titleNeeds || smallerFace(titleFontId) == titleFontId) {
      return {cutLine(renderer, title, titleFontId, titleStyle, titleWidth),
              cutLine(renderer, subtitle, subtitleFontId, subtitleStyle, subtitleWidth)};
    }
    titleFontId = smallerFace(titleFontId);
  }
}

// A title with one line of its own: on that in the first face that takes it, else on two in the smallest.
template <typename Renderer, typename FontStyle>
Fitted fitTitle(const Renderer& renderer, const char* text, const int fontId, const FontStyle fontStyle,
                const int width) {
  Fitted fitted = fitLine(renderer, text, fontId, fontStyle, width);
  if (!fitted.whole) {
    fitted = fit(renderer, text, fitted.fontId, fontStyle, width, 2 * renderer.getLineHeight(fitted.fontId));
  }
  return fitted;
}

// Draws the lines from `y` down, centred in `width` from `x` or starting there. Returns the y below the last.
template <typename Renderer, typename FontStyle>
int draw(const Renderer& renderer, const Fitted& text, const FontStyle fontStyle, const bool centered, const int x,
         const int width, int y, const bool black = true) {
  const int lineHeight = renderer.getLineHeight(text.fontId);
  for (const std::string& line : text.lines) {
    const int lineX = centered ? x + (width - renderer.getTextWidth(text.fontId, line.c_str(), fontStyle)) / 2 : x;
    renderer.drawText(text.fontId, lineX, y, line.c_str(), black, fontStyle);
    y += lineHeight;
  }
  return y;
}

// Draws one line where a line in `fontId` belongs: on that one's baseline, if it went down a face.
template <typename Renderer, typename FontStyle>
void drawLine(const Renderer& renderer, const Fitted& line, const int fontId, const FontStyle fontStyle, const int x,
              const int y, const bool black = true) {
  if (line.lines.empty()) return;
  const int down = renderer.getFontAscenderSize(fontId) - renderer.getFontAscenderSize(line.fontId);
  renderer.drawText(line.fontId, x, y + down, line.lines.front().c_str(), black, fontStyle);
}

// The value at the end of a list row, `gap` from a title `titleWidth` wide, in `width` for both: it has what the title
// leaves, or half the row where that is less.
template <typename Renderer, typename FontStyle>
Fitted fitRowValue(const Renderer& renderer, const char* value, const int fontId, const FontStyle fontStyle,
                   const int titleWidth, const int gap, const int width) {
  return fitLine(renderer, value, fontId, fontStyle, std::max(width / 2, width - gap - titleWidth));
}

// A label and its value: side by side, or the value below.
struct Row {
  Fitted label;
  Fitted value;
  bool beside = true;
  int height = 0;
};

// The space between a label and a value beside it.
inline constexpr int ROW_COLUMN_GAP = 4;

// `valueOffset` is where the value column starts, from the row's left edge. Below its label a text has all of `width`
// and the lines it needs: the screen gives the row the height it comes to.
template <typename Renderer, typename FontStyle>
Row fitRow(const Renderer& renderer, const char* label, const char* value, const int fontId, const FontStyle labelStyle,
           const FontStyle valueStyle, const int valueOffset, const int width) {
  constexpr int MAX_LINES = 8;
  const int lineHeight = renderer.getLineHeight(fontId);
  Row row;
  row.beside = renderer.getTextWidth(fontId, label, labelStyle) <= valueOffset - ROW_COLUMN_GAP &&
               renderer.getTextWidth(fontId, value, valueStyle) <= width - valueOffset;
  row.label = fit(renderer, label, fontId, labelStyle, width, MAX_LINES * lineHeight);
  row.value = fit(renderer, value, fontId, valueStyle, width, MAX_LINES * lineHeight);
  const int labelHeight = heightOf(renderer, row.label);
  const int valueHeight = heightOf(renderer, row.value);
  row.height = std::max(lineHeight, row.beside ? std::max(labelHeight, valueHeight) : labelHeight + valueHeight);
  return row;
}

template <typename Renderer, typename FontStyle>
void drawRow(const Renderer& renderer, const Row& row, const FontStyle labelStyle, const FontStyle valueStyle,
             const int x, const int valueX, const int y) {
  const int below = draw(renderer, row.label, labelStyle, /*centered=*/false, x, 0, y);
  draw(renderer, row.value, valueStyle, /*centered=*/false, row.beside ? valueX : x, 0, row.beside ? y : below);
}

}  // namespace BodyText
