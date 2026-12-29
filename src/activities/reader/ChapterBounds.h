#pragma once

class Epub;

// The run of spine items making up a contents entry's chapter, for the status bar's chapter page counter (#325, see
// ChapterPageSpan). first == last means the counter stays per spine. A function of the book alone.
struct ChapterBounds {
  // Longer runs are a coarse TOC (parts, not chapters): the counter stays per spine rather than
  // walk the spine table that far.
  static constexpr int MAX_FILES = 256;

  int toc = -2;  // -2: nothing resolved yet (-1 is a real answer: no TOC entry)
  int first = -1;
  int last = -1;

  // The chapter of entry `toc`, which is the one of the file `spine` (Epub::getTocIndexForSpineIndex).
  static ChapterBounds of(const Epub& epub, int toc, int spine);
};
