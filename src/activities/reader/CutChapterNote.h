#pragma once

#include <cstdint>

// The note over the first pages drawn of a chapter that ends before the book's does. It belongs to that chapter:
// counted in pages drawn, whichever they were, its second showing could come up in the whole chapter after it.
//
// The decision alone, apart from the reader, so the host can test it.
class CutChapterNote {
 public:
  // The chapter on screen is cut short. True when it was not the last one said so of: it gets its note.
  bool arm(const int spine) {
    if (spine == spine_) return false;
    spine_ = spine;
    left_ = kPages;
    return true;
  }

  // Whether a page of `spine` about to be drawn carries the note; counts it.
  bool take(const int spine) {
    if (spine != spine_ || left_ == 0) return false;
    --left_;
    return true;
  }

 private:
  static constexpr uint8_t kPages = 2;
  int spine_ = -1;
  uint8_t left_ = 0;
};
