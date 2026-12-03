#pragma once

#include <cstddef>
#include <cstdint>

#include "InputFirst.h"

// What a page start carries: Markdown's, zero for TXT.
struct LinePageState {
  uint8_t inCodeBlock = 0;  // 1: the page starts inside a fenced code block
  uint32_t table = 0;       // MdReaderActivity::TableContext::pack(); 0: no table open
  bool operator==(const LinePageState&) const = default;
};

// What the line readers (TXT, Markdown) give the index build: one page laid out at a time.
class LinePager {
 public:
  enum class Layout : uint8_t {
    Page,    // a page was laid out: nextOffset and end are set
    End,     // no page at `offset`: the end of the file, or only text that lays out to no lines (TXT's blank tail)
    Failed,  // the page could not be laid out: a read error or a failed allocation
  };

  virtual ~LinePager() = default;
  // Lays out the page at `offset`, starting in `start`.
  virtual Layout layoutIndexPage(size_t offset, const LinePageState& start, size_t& nextOffset, LinePageState& end) = 0;
  // A page starts at `offset` in `start`: page 0 first, then every page the build reaches.
  virtual void addIndexPage(size_t offset, const LinePageState& start) = 0;
};

// The page-index loop of the line readers as a resumable step: each call lays out pages until its time budget is
// spent, and the next call continues where the cursor stands.
class LineIndexBuild {
 public:
  // Failed: a page could not be laid out, or one did not move the cursor. The pages before it stand, but the index
  // stops short of the file, so it must not be saved as the book's.
  enum class Status : uint8_t { Building, Complete, Failed };

  explicit LineIndexBuild(size_t fileSize) : fileSize_(fileSize) {}

  Status step(LinePager& pager, uint32_t budgetMs);
  bool complete() const { return status_ == Status::Complete; }
  bool failed() const { return status_ == Status::Failed; }
  size_t cursor() const { return cursor_; }  // where the next page starts: the bytes laid out
  size_t pagesLaidOut() const { return laidOut_; }
  uint32_t steps() const { return steps_; }  // calls of step() that ran

  // The page count to show while building, from the pages known (the index's length).
  int estimatedTotal(size_t pagesKnown) const {
    return estimateTotal(static_cast<uint32_t>(laidOut_), static_cast<uint32_t>(pagesKnown),
                         static_cast<uint32_t>(cursor_), static_cast<uint32_t>(fileSize_), complete());
  }
  // Complete, or nothing laid out: pagesKnown. Else the pages laid out scaled by the file size over the bytes they
  // took, never below pagesKnown. In 64 bits: 2,000 pages of a 3 MB file overflow 32.
  static int estimateTotal(uint32_t pagesLaidOut, uint32_t pagesKnown, uint32_t cursor, uint32_t fileSize,
                           bool complete);

 private:
  size_t fileSize_;
  size_t cursor_ = 0;
  size_t laidOut_ = 0;
  uint32_t steps_ = 0;
  LinePageState state_;
  bool started_ = false;
  Status status_ = Status::Building;
};

// What the reader waits for from the build, if anything.
enum class IndexWait : uint8_t {
  None,        // the page on screen is laid out; nothing waits on the build
  NextPage,    // a forward turn from the last page laid out, owed to the next slice; no popup
  Position,    // the target lies beyond the pages laid out: the Indexing popup
  WholeIndex,  // the heading list (Markdown's ToC) needs the finished index: the Indexing popup
};

// Behind the popup only Back acts.
constexpr bool showsIndexPopup(const IndexWait w) {
  switch (w) {
    case IndexWait::None:
    case IndexWait::NextPage:
      return false;
    case IndexWait::Position:
    case IndexWait::WholeIndex:
      return true;
  }
  return false;
}

// A slice the reader waits on goes on through a press (InputFirst.h); once the page asked for is up, the slices lay
// out the pages after it and a press holds them.
constexpr InputFirst::Work indexSliceWork(const IndexWait w) {
  switch (w) {
    case IndexWait::None:
      return InputFirst::Work::ChapterBehindPage;
    case IndexWait::NextPage:
    case IndexWait::Position:
    case IndexWait::WholeIndex:
      return InputFirst::Work::ChapterForPage;
  }
  return InputFirst::Work::ChapterForPage;
}

// The line readers' decisions around the build, apart from the activity so the host can test them
// (LineReaderActivity::goToNextPage, runIndexSlice).

// `index`, in these: the state of the reader's index. Building while a build runs; Complete once whole (the cache, or a
// build that reached the end of the text); Failed when its build failed: the pages laid out serve the session, but the
// index stops short of the book, so it has no last page, no exact count and no 100 %.

// What a forward turn does, from the page shown and the pages known.
enum class ForwardTurn : uint8_t {
  Turn,          // the next page is known: turn to it
  WaitNextPage,  // the last page known, and the build goes on: the next slice lays out the next one (no popup)
  Finish,        // the last page of a complete index: the finished-book flow
  Stay,          // the last page of an index cut short: nothing follows that the reader can lay out
};
constexpr ForwardTurn forwardTurn(const int page, const int pages, const LineIndexBuild::Status index) {
  if (page < pages - 1) return ForwardTurn::Turn;
  switch (index) {
    case LineIndexBuild::Status::Building:
      return ForwardTurn::WaitNextPage;
    case LineIndexBuild::Status::Complete:
      return ForwardTurn::Finish;
    case LineIndexBuild::Status::Failed:
      return ForwardTurn::Stay;
  }
  return ForwardTurn::Stay;
}

// The status bar marks the total as an estimate ("~").
constexpr bool pageCountIsEstimate(const LineIndexBuild::Status index) {
  return index != LineIndexBuild::Status::Complete;
}

// The percent a progress record carries (progress.bin, which Home and the Library show): 100 only from a complete
// index, whose last page is the book's.
constexpr int recordedPercent(const int percent, const LineIndexBuild::Status index) {
  return index != LineIndexBuild::Status::Complete && percent > 99 ? 99 : percent;
}

// The cache is written once, for a build that reached the end of the text: never a partial one.
constexpr bool savesIndexCache(const LineIndexBuild::Status slice) { return slice == LineIndexBuild::Status::Complete; }

// What a slice did to the reader's wait.
struct IndexWaitSettle {
  IndexWait wait = IndexWait::None;  // the wait from now on
  int page = -1;                     // >= 0: the Position wait landed here: show it
  bool turn = false;                 // the NextPage wait came through: turn forward once the lock is let go
  bool whole = false;                // the WholeIndex wait came through: the index is complete, act on it
};
// `resolved`: resolveReadTarget() of the wait's target after the slice, the index counting as complete once the build
// has ended; -1 while it does not cover it. `page`: the page shown. `target`: the wait's LineReadTarget::value (for
// NextPage, the page after the one shown when the turn was asked). `index`: after the slice.
constexpr IndexWaitSettle settleIndexWait(const IndexWait wait, const int resolved, const int page,
                                          const uint32_t target, const LineIndexBuild::Status index) {
  switch (wait) {
    case IndexWait::None:
      return {};
    case IndexWait::Position:
      if (resolved < 0) return {IndexWait::Position, -1, false};
      return {IndexWait::None, resolved, false};
    case IndexWait::NextPage:
      if (page + 1 != static_cast<int>(target)) return {};  // the reader went elsewhere since: the turn is void
      if (resolved < 0) return {IndexWait::NextPage, -1, false};
      // The build failed before the page asked for: the wait ends without the turn, which would find no next page.
      if (index == LineIndexBuild::Status::Failed && resolved != static_cast<int>(target)) return {};
      return {IndexWait::None, -1, true};
    case IndexWait::WholeIndex:
      switch (index) {
        case LineIndexBuild::Status::Building:
          return {IndexWait::WholeIndex, -1, false, false};
        case LineIndexBuild::Status::Complete:
          return {IndexWait::None, -1, false, true};
        case LineIndexBuild::Status::Failed:
          // The headings stop short of the book: the wait ends without acting on them, not a ToC that looks whole.
          return {};
      }
      return {};
  }
  return {};
}

// Whether a progress.bin write for `page` may replace the record on the card. The record is the byte offset of the
// page shown: a page outside the index has none (the record would name the book's start), and while the reader waits
// for its position (after a relayout, a starred page beyond the build) the record on the card is the one it waits
// for.
constexpr bool replacesSavedProgress(const IndexWait wait, const int page, const size_t pagesKnown) {
  return wait != IndexWait::Position && page >= 0 && static_cast<size_t>(page) < pagesKnown;
}

// What a request for the heading list (Confirm, the touch gesture, the ToC button) does.
enum class TocPress : uint8_t {
  WaitForIndex,  // the build runs: the Indexing popup until it ends
  Open,          // the index is complete and has headings
  Nothing,       // a complete index without headings
  Refuse,        // the index stops short of the book: its headings do, too, and the ToC would look whole
};
constexpr TocPress tocPress(const LineIndexBuild::Status index, const bool hasHeadings) {
  switch (index) {
    case LineIndexBuild::Status::Building:
      return TocPress::WaitForIndex;
    case LineIndexBuild::Status::Complete:
      return hasHeadings ? TocPress::Open : TocPress::Nothing;
    case LineIndexBuild::Status::Failed:
      return TocPress::Refuse;
  }
  return TocPress::Nothing;
}
