#pragma once

#include <cstdint>

// The note over the first pages drawn of a chapter that ends before the book's does, and over its last page once the
// reader turns on from there. It belongs to that chapter: counted in pages drawn, whichever they were, its second
// showing could come up in the whole chapter after it.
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

  // Whether page `page` of `spine`, about to be drawn, carries the note; counts it.
  bool take(const int spine, const int page) {
    page_ = -1;
    if (spine != spine_ || left_ == 0) return false;
    --left_;
    page_ = page;
    return true;
  }

  // A page is drawn that take() is not asked about, as those of a chapter being built are: none of them bears the note.
  void drawnWithout() { page_ = -1; }

  // A turn on from `page`, the last one of `spine`, which is cut short. True when the note is not on that page: the
  // turn waits, and the page is drawn again with it. Not over the page from the start, whose first lines it covers.
  bool holdTurn(const int spine, const int page) {
    if (spine == spine_ && page == page_) return false;
    if (spine != spine_ || left_ == 0) left_ = 1;
    spine_ = spine;
    return true;
  }

 private:
  static constexpr uint8_t kPages = 2;
  int spine_ = -1;
  uint8_t left_ = 0;
  int page_ = -1;  // the page drawn last, if it bears the note
};
