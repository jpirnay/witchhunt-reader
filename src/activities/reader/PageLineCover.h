#pragma once

#include <Epub/Page.h>

#include <algorithm>

// The rows of the screen something opened over the reader's page paints over it. They grow over a line of the page's
// text either edge would cut, so the line goes whole: half a line of text beside a rule reads as a fault.
struct PageLineCover {
  int top = 0;
  int bottom = 0;

  // `page` is drawn with its top at `pageY`, its lines `lineHeight` high. A vertical page's lines run across the screen
  // and stay.
  static PageLineCover of(const Page& page, const int pageY, const int lineHeight, const int top, const int bottom) {
    PageLineCover cover{top, bottom};
    if (page.isVertical()) return cover;
    for (const auto& element : page.elements) {
      if (!element || element->getTag() != TAG_PageLine) continue;
      const int line = pageY + element->yPos;  // its top
      if (line < top && line + lineHeight > top) cover.top = std::min(cover.top, line);
      if (line < bottom && line + lineHeight > bottom) cover.bottom = std::max(cover.bottom, line + lineHeight);
    }
    return cover;
  }
};
