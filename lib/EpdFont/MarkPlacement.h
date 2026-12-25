#pragma once

#include <cstdint>

#include "EpdFontData.h"

/// Where the marks of a letter are drawn when no anchor table says it (combiningMark), one letter at a time: onLetter()
/// with the letter's bitmap, then place() for each mark after it. Lengths are pixels, x along the text and y up from
/// the baseline, whatever way the text runs on the screen.
///
/// Two Hebrew marks on one side of a letter stand side by side, the later one on the left: a vowel and an accent below
/// (Bible text), a vowel and a meteg. Centered both, they were drawn into each other. Latin and Arabic marks go on top
/// of each other instead, and stay where they were.
class MarkPlacement {
 public:
  struct Offset {
    int along;  // from the letter's pen to the mark's, along the text
    int raise;  // above the mark's own height
  };

  void onLetter(const int left, const int width, const int top) {
    left_ = left;
    width_ = width;
    top_ = top;
    count_ = 0;
  }

  Offset place(const uint32_t cp, const int markLeft, const int markTop, const int markWidth, const int markHeight) {
    const combiningMark::Anchor anchor = combiningMark::anchorFor(cp);
    const int raise = combiningMark::raiseAboveBase(anchor, markTop, markHeight, top_);
    int along = combiningMark::anchorOver(anchor, 0, left_, width_, markLeft, markWidth);
    if (cp >= 0x0591 && cp <= 0x05C7) {
      Box box{along + markLeft, markWidth, markTop + raise, markTop + raise - markHeight};
      // A mark that is told by its place (dagesh, the shin and sin dots, holam) keeps it.
      if (anchor == combiningMark::Anchor::CenterRaised) box.left = clearOf(box);
      along = box.left - markLeft;
      if (count_ < MAX_MARKS) marks_[count_++] = box;
    }
    return {along, raise};
  }

 private:
  struct Box {
    int left, width, top, bottom;
  };
  // A pointed letter of the Hebrew Bible has up to four: a dot, a vowel, a meteg and an accent.
  static constexpr int MAX_MARKS = 4;
  static constexpr int GAP_PX = 1;

  // The left edge at which `box` touches none of the letter's marks so far, moved left as far as it takes.
  int clearOf(Box box) const {
    for (int i = 0; i < count_; ++i) {
      const Box& other = marks_[i];
      const bool beside = box.left >= other.left + other.width + GAP_PX || box.left + box.width + GAP_PX <= other.left;
      if (beside || box.bottom >= other.top || other.bottom >= box.top) continue;
      box.left = other.left - GAP_PX - box.width;
      i = -1;  // it may stand on one it was clear of; each step goes further left, so this ends
    }
    return box.left;
  }

  int left_ = 0;
  int width_ = 0;
  int top_ = 0;
  int count_ = 0;
  Box marks_[MAX_MARKS] = {};
};
