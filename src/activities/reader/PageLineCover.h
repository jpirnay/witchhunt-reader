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
    for (const auto& element : page.elements) {
      if (!element || element->getTag() != TAG_PageLine) continue;
      const int line = pageY + element->yPos;  // its top
      if (line >= bottom) continue;
      // Each line's own height: a heading's is not the running text's.
      const TextBlock* const text = static_cast<const PageLine&>(*element).getBlock();
      const int end = line + (text ? text->textHeight(renderer, fontId) : 0);
      if (line < top && end > top) cover.top = std::min(cover.top, line);
      if (end > bottom) cover.bottom = std::max(cover.bottom, end);
    }
    return cover;
  }
};
