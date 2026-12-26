#pragma once

#include <algorithm>

// The percent that goes into progress.bin with a page of a chapter whose page count is not known: one still being laid
// out, or laid out anew. How far the page is into it cannot be worked out, and the 0 that stood for that is what Home
// and the Library then showed, "0 %" for a book half read, until it was opened again.
class SavedPercent {
 public:
  // The percent of a page in a chapter with a count, or of the record the book was opened with. 100 is the finished
  // book's mark, not how far a page is: a book opened again from it has no percent yet.
  constexpr void note(const int spineIndex, const int percent) {
    spine_ = percent < 100 ? spineIndex : -1;
    percent_ = percent;
  }
  // The last one known in the chapter, a few pages off at most; in another chapter where that begins (`chapterStart`).
  constexpr int withoutCount(const int spineIndex, const int chapterStart) const {
    return spineIndex == spine_ ? std::max(percent_, chapterStart) : chapterStart;
  }

 private:
  int spine_ = -1;
  int percent_ = 0;
};
