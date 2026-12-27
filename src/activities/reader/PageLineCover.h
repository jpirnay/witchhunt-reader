#pragma once

#include <Epub/Page.h>

#include <algorithm>

// The rows of the screen something opened over the reader's page paints over it. They grow over a line of the page's
// text either edge would cut, so the line goes whole: half a line of text beside a rule reads as a fault.
struct PageLineCover {
  int top = 0;
  int bottom = 0;

  // `page` is drawn in `fontId` with its top at `pageY`. A vertical page's lines run across the screen and stay.
  static PageLineCover of(const Page& page, const GfxRenderer& renderer, const int fontId, const int pageY,
                          const int top, const int bottom) {
    PageLineCover cover{top, bottom};
    if (page.isVertical()) return cover;
    page.forEachTextLine(renderer, fontId, 0, pageY, [&](const PageTextLine& text) {
      const int line = text.y;  // its top
      if (line >= bottom) return;
      // Each line's own height: a heading's is not the running text's.
      const int end = line + text.block.textHeight(renderer, fontId);
      if (line < top && end > top) cover.top = std::min(cover.top, line);
      if (end > bottom) cover.bottom = std::max(cover.bottom, end);
    });
    return cover;
  }
};
