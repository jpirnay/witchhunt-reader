#pragma once

#include <Epub/Section.h>

#include <algorithm>
#include <array>
#include <cstdint>

// Which chapters the reader builds again when it opens them from their cache: those whose build ran short of memory
// and left less than the book has (a chapter cut off, images left out, a table row as paragraphs, styles skipped, a
// script unshaped), or could not read the texts of its notes. Once each while the reader is open. A build that comes
// out no better stands until the book is opened again: a chapter the heap can never hold would otherwise be built at
// every page turn into it.
//
// A list of the chapters, not the last one: with only the last remembered, a reader going back and forth over the
// border of two such chapters had each of them built at every crossing.
//
// The decision alone, apart from the reader, so the host can test it.
class ChapterRebuilds {
 public:
  // Whether another build of `section`, just built or loaded, can come out better: with more memory, or when the card
  // reads. A chapter that its own markup or the page limit ends comes out the same every time.
  static bool canComeOutBetter(const Section& section) {
    return section.isCutForHeap() || section.isImageHeaderDegraded() || section.isTableRowDegraded() ||
           section.isShapingDegraded() || section.isCssLowHeapDegraded();
  }

  // True when the loaded `section` wants a build and has not had one yet; the chapter counts as built from then on.
  bool due(const Section& section, const int spine) {
    const bool owed = owed_ == spine;
    if (owed) owed_ = kNone;
    const bool lacks = canComeOutBetter(section);
    const bool first = lacks && note(spine);
    return first || (owed && (lacks || section.isTruncatedCache()));
  }

  // The chapter is owed a build at its next entry though it has had one: that one is under way and may be walked out
  // of, or was given up, failed or came out short and another with more memory is to follow. The chapter's file is then
  // still the one there was. Not where that turns out to lack nothing, as another layout of the chapter may.
  void owe(const int spine) { owed_ = spine; }
  // The build came to its end, and what there is of the chapter now stands.
  void settled(const int spine) {
    if (owed_ == spine) owed_ = kNone;
  }

  // Whether the loaded `section`, laid out without the book's style, is built again with it. At once where the reader
  // has switched the style on since; where it was tried and there was no memory for it, only as one that is due
  // (`isDue`, what due() said of it): with a style that never fits the reader waited at every entry.
  static bool wantsStyle(const Section& section, const bool isDue) {
    return section.isEmbeddedStyleFallback() && (isDue || !section.isCssLowHeapDegraded());
  }

  // The chapter has had its build. False when it had one before, or the list is full.
  bool note(const int spine) {
    const auto end = spines_.begin() + count_;
    if (count_ == spines_.size() || std::find(spines_.begin(), end, spine) != end) return false;
    spines_[count_++] = static_cast<uint16_t>(spine);
    return true;
  }

 private:
  // Far more than a sitting meets. Past it nothing is built again, rather than anything twice.
  std::array<uint16_t, 64> spines_{};
  uint8_t count_ = 0;
  static constexpr int kNone = -1;
  int owed_ = kNone;
};
