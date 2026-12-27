#pragma once

#include <Epub/Section.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>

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
  static bool canComeOutBetter(const Section& section) { return lacksOf(section) != 0; }

  // True when the loaded `section` wants a build and has not had one yet; the chapter counts as built from then on.
  bool due(const Section& section, const int spine) {
    const bool owed = owed_ == spine;
    if (owed) owed_ = kNone;
    const bool lacks = canComeOutBetter(section);
    const bool first = lacks && note(spine);
    return first || (owed && (lacks || section.isTruncatedCache()));
  }

  // What the loaded or just built `section` has less of than the book, for want of memory: a bit for each kind. Its
  // notes' texts only when just built.
  static uint8_t lacksOf(const Section& section) {
    return static_cast<uint8_t>((section.isCutForHeap() ? 1 : 0) | (section.isImageHeaderDegraded() ? 2 : 0) |
                                (section.isTableRowDegraded() ? 4 : 0) | (section.isShapingDegraded() ? 8 : 0) |
                                (section.isCssLowHeapDegraded() ? 16 : 0) |
                                (section.isFootnotePreviewsUnresolved() ? 32 : 0));
  }

  // The chapter is owed a build at its next entry though it has had one: that one is under way and may be walked out
  // of, or was given up, failed or came out short and another with more memory is to follow. The chapter's file is then
  // still the one there was. Not where that turns out to lack nothing, as another layout of the chapter may.
  void owe(const int spine) { owed_ = spine; }
  bool isOwed(const int spine) const { return owed_ == spine; }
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

  // The build the chapter was due never came to its end: it is due again.
  void forget(const int spine) {
    const auto end = spines_.begin() + count_;
    const auto it = std::find(spines_.begin(), end, spine);
    if (it != end) *it = spines_[--count_];
  }

 private:
  // Far more than a sitting meets. Past it nothing is built again, rather than anything twice.
  std::array<uint16_t, 64> spines_{};
  uint8_t count_ = 0;
  static constexpr int kNone = -1;
  int owed_ = kNone;
};

// The chapter on screen, opened from a file that lacks something, and the build it is due: that runs behind its page
// (Background-B's first target), as the reader waited 4 s for it before (X3, 2026-12-27: the page after 1.1 s, the
// better one at the turn after it). With the display's second buffer lent first, which always comes back; with it
// released, the most memory there is, where a lent one cannot be enough or was not.
class SecondTry {
 public:
  enum class Memory : uint8_t { Lent, Released };

  // `mayRelease`: false on a board that never gives the buffer to the heap.
  void owe(const int spine, const Section& shown, const bool mayRelease) {
    spine_ = spine;
    mayRelease_ = mayRelease;
    const bool most = shown.isTruncatedCache() || shown.isEmbeddedStyleFallback();
    memory_ = most && mayRelease ? Memory::Released : Memory::Lent;
  }
  void drop() { spine_ = kNone; }
  bool owed(const int spine) const { return spine >= 0 && spine_ == spine; }
  int spine() const { return spine_; }
  Memory memory() const { return memory_; }

  // The buffer cannot be lent now, or there is not the little heap a build in it needs. False where nothing is left to
  // give: the try waits.
  bool releaseInstead() {
    if (memory_ == Memory::Released || !mayRelease_) return false;
    memory_ = Memory::Released;
    return true;
  }
  // The memory a build begins in now; none while it has to wait. Whoever has the buffer in a standing lend (the C3's
  // Bluetooth radio) gives it back before anything asks whether it is there: the build would have neither the lent
  // buffer nor the room a released one leaves, and one that comes to nothing marks the chapter as one that no memory
  // helps. The block comes home as a copy of the write buffer, so `showPage` puts the page on the glass there first.
  // `heapForLend`: whether the heap has what a build in the lent buffer takes beside it.
  template <typename Display, typename ShowPage, typename HeapForLend>
  std::optional<Memory> memoryNow(const Display& display, const ShowPage& showPage, const HeapForLend& heapForLend) {
    if (display.standingLendHeld()) {
      showPage();
      if (!display.reclaimSecondaryBuffer()) return std::nullopt;
    }
    if (memory_ == Memory::Lent && !(display.hasSecondaryBuffer() && heapForLend()) && !releaseInstead()) {
      return std::nullopt;
    }
    return memory_;
  }
  // A build came to its end. `whole`: it lacks nothing. One that does, or that came to nothing, is followed by one
  // with more memory while there is more to give.
  void ended(const bool whole) {
    if (whole || !releaseInstead()) drop();
  }

  // Whether `built`, which is no worse than the file `shown` was read from (Section::keepBuild), has more of the book:
  // of the kinds it can lack, one that `shown` does.
  static bool better(const Section& built, const Section& shown) {
    if (shown.isTruncatedCache()) return true;  // kept only where it got further
    if (shown.isEmbeddedStyleFallback() && !built.isEmbeddedStyleFallback()) return true;
    return (ChapterRebuilds::lacksOf(shown) & ~ChapterRebuilds::lacksOf(built)) != 0;
  }

 private:
  static constexpr int kNone = -1;
  int spine_ = kNone;
  Memory memory_ = Memory::Lent;
  bool mayRelease_ = false;
};
