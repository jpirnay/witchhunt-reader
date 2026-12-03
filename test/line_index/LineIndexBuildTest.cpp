#include <Arduino.h>
#include <MdHeadingScan.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "LineIndexBuild.h"
#include "LineReadTarget.h"

namespace {

// A page is 18 lines; a line ends after '\n' or after 60 bytes.
class FakeTxtPager : public LinePager {
 public:
  explicit FakeTxtPager(std::string text) : text_(std::move(text)) {}

  std::vector<size_t> offsets;
  std::vector<LinePageState> states;

  Layout layoutIndexPage(size_t offset, const LinePageState& start, size_t& nextOffset, LinePageState& end) override {
    if (offset >= text_.size()) return Layout::End;
    size_t pos = offset;
    end = start;
    for (int line = 0; line < 18 && pos < text_.size(); ++line) {
      const size_t lineStart = pos;
      while (pos < text_.size() && pos - lineStart < 60) {
        if (text_[pos++] == '\n') break;
      }
      onLine(text_.substr(lineStart, pos - lineStart), end);
    }
    onPage(offset, pos);
    nextOffset = pos;
    return Layout::Page;
  }
  void addIndexPage(size_t offset, const LinePageState& start) override {
    offsets.push_back(offset);
    states.push_back(start);
  }

 protected:
  virtual void onLine(const std::string&, LinePageState&) {}
  virtual void onPage(size_t, size_t) {}
  const std::string text_;
};

class FakeMdPager : public FakeTxtPager {
 public:
  explicit FakeMdPager(std::string text) : FakeTxtPager(std::move(text)), scan(headings) {}
  std::vector<MdHeading> headings;
  MdHeadingScan scan;

 protected:
  void onLine(const std::string& line, LinePageState& st) override {
    if (line.rfind("```", 0) == 0) {
      st.inCodeBlock = st.inCodeBlock ? 0 : 1;
    } else if (!st.inCodeBlock) {
      st.table = line[0] == '|' ? st.table + 1 : 0;
    }
  }
  void onPage(size_t offset, size_t next) override {
    scan.feed(reinterpret_cast<const uint8_t*>(text_.data()) + offset, next - offset, offset);
  }
};

std::string makeText() {
  std::string s;
  uint32_t seed = 12345;
  while (s.size() < 40000) {
    seed = seed * 1103515245u + 12345u;
    const size_t len = (seed >> 16) % 140;
    s.append(len, static_cast<char>('a' + (seed >> 8) % 26));
    s += '\n';
  }
  return s;
}

constexpr int kBlocks = 40;
std::string makeMarkdown() {
  std::string s;
  for (int i = 0; i < kBlocks; ++i) {
    s += "# Part\r\n";
    for (int p = 0; p < 6; ++p)
      s += "Some prose that fills the page with words and more words, line " + std::to_string(p) + ".\n";
    s += "```\n# not a heading\n| a | b |\n```\n";
    s += "| h1 | h2 |\n| -- | -- |\n| x | y |\n";
    s += "## Section\n";
  }
  return s;
}

struct OldLoopPager : FakeTxtPager {
  using FakeTxtPager::FakeTxtPager;
};

// TxtReaderActivity::buildPageIndex before this change.
std::vector<size_t> oldLoop(FakeTxtPager& pager, size_t size) {
  std::vector<size_t> out{0};
  size_t offset = 0;
  while (offset < size) {
    size_t next = offset;
    LinePageState end;
    if (pager.layoutIndexPage(offset, LinePageState{}, next, end) != LinePager::Layout::Page) break;
    if (next <= offset) break;
    offset = next;
    if (offset < size) out.push_back(offset);
  }
  return out;
}

class ScriptedPager : public LinePager {
 public:
  ScriptedPager(int failAt, int stallAt, int endAt = -1) : failAt_(failAt), stallAt_(stallAt), endAt_(endAt) {}
  std::vector<size_t> offsets;
  Layout layoutIndexPage(size_t offset, const LinePageState&, size_t& next, LinePageState&) override {
    const int n = calls_++;
    if (n == failAt_) return Layout::Failed;
    if (n == endAt_) return Layout::End;
    next = n == stallAt_ ? offset : offset + 10;
    return Layout::Page;
  }
  void addIndexPage(size_t offset, const LinePageState&) override { offsets.push_back(offset); }

 private:
  int failAt_, stallAt_, endAt_, calls_ = 0;
};

}  // namespace

TEST(LineIndexBuildTest, SlicedTxtMatchesOneRun) {
  const std::string text = makeText();
  FakeTxtPager whole(text), sliced(text);
  LineIndexBuild one(text.size());
  ASSERT_EQ(one.step(whole, UINT32_MAX), LineIndexBuild::Status::Complete);
  host_clock::Ticking tick(1);
  LineIndexBuild many(text.size());
  while (many.step(sliced, 3) == LineIndexBuild::Status::Building) {
  }
  EXPECT_GT(many.steps(), 1u);
  EXPECT_EQ(sliced.offsets, whole.offsets);
}

TEST(LineIndexBuildTest, SlicedMarkdownCarriesStateAndHeadings) {
  const std::string text = makeMarkdown();
  FakeMdPager whole(text), sliced(text);
  LineIndexBuild one(text.size());
  ASSERT_EQ(one.step(whole, UINT32_MAX), LineIndexBuild::Status::Complete);
  whole.scan.finish();
  host_clock::Ticking tick(1);
  LineIndexBuild many(text.size());
  while (many.step(sliced, 3) == LineIndexBuild::Status::Building) {
  }
  sliced.scan.finish();
  EXPECT_GT(many.steps(), 1u);
  EXPECT_EQ(sliced.offsets, whole.offsets);
  EXPECT_EQ(sliced.states, whole.states);
  EXPECT_EQ(sliced.headings, whole.headings);
  bool code = false, table = false;
  for (const auto& s : sliced.states) {
    code |= s.inCodeBlock == 1;
    table |= s.table != 0;
  }
  EXPECT_TRUE(code);
  EXPECT_TRUE(table);
  EXPECT_EQ(sliced.headings.size(), static_cast<size_t>(2 * kBlocks));
}

TEST(LineIndexBuildTest, MatchesTheOldLoop) {
  const std::string text = makeText();
  FakeTxtPager a(text), b(text);
  LineIndexBuild build(text.size());
  ASSERT_EQ(build.step(a, UINT32_MAX), LineIndexBuild::Status::Complete);
  EXPECT_EQ(a.offsets, oldLoop(b, text.size()));
}

TEST(LineIndexBuildTest, EmptyFileCompletesWithNoPages) {
  FakeTxtPager pager("");
  LineIndexBuild build(0);
  EXPECT_EQ(build.step(pager, 40), LineIndexBuild::Status::Complete);
  EXPECT_TRUE(pager.offsets.empty());
}

TEST(LineIndexBuildTest, LayoutFailureEndsTheBuild) {
  ScriptedPager pager(2, -1);
  LineIndexBuild build(10000);
  EXPECT_EQ(build.step(pager, UINT32_MAX), LineIndexBuild::Status::Failed);
  EXPECT_EQ(pager.offsets.size(), 3u);
  EXPECT_EQ(build.pagesLaidOut(), 2u);
}

// A read error or a failed allocation is not the end of the text: the index it leaves stops short, and saved as
// complete it would be reused as the whole book until a layout setting changed.
TEST(LineIndexBuildTest, AFailedLayoutIsNotComplete) {
  ScriptedPager pager(2, -1);
  LineIndexBuild build(10000);
  const LineIndexBuild::Status status = build.step(pager, UINT32_MAX);
  EXPECT_NE(status, LineIndexBuild::Status::Complete);
  EXPECT_NE(status, LineIndexBuild::Status::Building);
  EXPECT_FALSE(build.complete());
  EXPECT_EQ(build.step(pager, UINT32_MAX), status);  // ended: a later step lays out nothing
  EXPECT_EQ(pager.offsets.size(), 3u);
  EXPECT_EQ(status, LineIndexBuild::Status::Failed);
  EXPECT_TRUE(build.failed());
}

// The text can end before the file does (TXT: a tail of blank lines lays out to no lines). That is the end of the
// content, as it always was, not a failure.
TEST(LineIndexBuildTest, TheTextEndingBeforeTheFileCompletes) {
  ScriptedPager pager(-1, -1, 2);
  LineIndexBuild build(10000);
  EXPECT_EQ(build.step(pager, UINT32_MAX), LineIndexBuild::Status::Complete);
  EXPECT_TRUE(build.complete());
  EXPECT_FALSE(build.failed());
  EXPECT_EQ(pager.offsets.size(), 3u);
}

// A page that does not move the cursor would loop for good. The build stops there and cannot vouch for the bytes after
// it: a failure, not the end.
TEST(LineIndexBuildTest, NoProgressEndsTheBuild) {
  ScriptedPager pager(-1, 1);
  LineIndexBuild build(10000);
  EXPECT_EQ(build.step(pager, UINT32_MAX), LineIndexBuild::Status::Failed);
  EXPECT_FALSE(build.complete());
  EXPECT_EQ(pager.offsets.size(), 2u);
}

TEST(LineIndexBuildTest, CompleteOnlyAtTheEnd) {
  const std::string text = makeText();
  FakeTxtPager pager(text);
  host_clock::Ticking tick(1);
  LineIndexBuild build(text.size());
  LineIndexBuild::Status status;
  while ((status = build.step(pager, 0)) == LineIndexBuild::Status::Building) {
    EXPECT_LT(build.cursor(), text.size());
    EXPECT_FALSE(build.complete());
  }
  EXPECT_TRUE(build.complete());
  EXPECT_EQ(build.cursor(), text.size());
}

TEST(IndexWaitTest, OnlyAPositionOrTocWaitShowsThePopup) {
  EXPECT_FALSE(showsIndexPopup(IndexWait::None));
  EXPECT_FALSE(showsIndexPopup(IndexWait::NextPage));
  EXPECT_TRUE(showsIndexPopup(IndexWait::Position));
  EXPECT_TRUE(showsIndexPopup(IndexWait::WholeIndex));
}

TEST(IndexWaitTest, TheTocWaitShowsThePopupAndKeepsTheSlicesGoing) {
  EXPECT_TRUE(showsIndexPopup(IndexWait::WholeIndex));
  InputFirst::Press held;
  held.gestureOpen = true;
  EXPECT_TRUE(InputFirst::mayRunSlice(indexSliceWork(IndexWait::WholeIndex), held));
}

// The ToC wait ends with the build: opened on a complete index, not on one cut short (its headings stop short of the
// book), and in neither case does the popup stay.
TEST(IndexDecisionTest, TheTocWaitEndsWithTheBuild) {
  using S = LineIndexBuild::Status;
  IndexWaitSettle s = settleIndexWait(IndexWait::WholeIndex, -1, 0, 0, S::Building);
  EXPECT_EQ(s.wait, IndexWait::WholeIndex);
  EXPECT_FALSE(s.whole);
  EXPECT_FALSE(s.turn);
  s = settleIndexWait(IndexWait::WholeIndex, 7, 0, 0, S::Complete);
  EXPECT_EQ(s.wait, IndexWait::None);
  EXPECT_TRUE(s.whole);
  EXPECT_EQ(s.page, -1);
  s = settleIndexWait(IndexWait::WholeIndex, 7, 0, 0, S::Failed);
  EXPECT_EQ(s.wait, IndexWait::None);
  EXPECT_FALSE(s.whole);
  EXPECT_FALSE(showsIndexPopup(s.wait));
}

TEST(IndexDecisionTest, OtherWaitsNeverReportTheWholeIndex) {
  using S = LineIndexBuild::Status;
  EXPECT_FALSE(settleIndexWait(IndexWait::Position, 3, 0, 3, S::Complete).whole);
  EXPECT_FALSE(settleIndexWait(IndexWait::NextPage, 3, 2, 3, S::Complete).whole);
  EXPECT_FALSE(settleIndexWait(IndexWait::None, 3, 0, 0, S::Complete).whole);
}

TEST(IndexWaitTest, AWaitingReaderKeepsTheSlicesGoingThroughAPress) {
  InputFirst::Press held;
  held.gestureOpen = true;
  EXPECT_FALSE(InputFirst::mayRunSlice(indexSliceWork(IndexWait::None), held));
  EXPECT_TRUE(InputFirst::mayRunSlice(indexSliceWork(IndexWait::NextPage), held));
  EXPECT_TRUE(InputFirst::mayRunSlice(indexSliceWork(IndexWait::Position), held));
  InputFirst::Press turn;
  turn.turnWaiting = true;
  EXPECT_FALSE(InputFirst::mayRunSlice(indexSliceWork(IndexWait::Position), turn));
}

TEST(LineIndexBuildTest, EstimateScalesThePagesLaidOutByTheBytes) {
  EXPECT_EQ(LineIndexBuild::estimateTotal(10, 11, 1000, 10000, false), 100);
  EXPECT_EQ(LineIndexBuild::estimateTotal(3, 4, 9000, 10000, false), 4);                // never below the pages known
  EXPECT_EQ(LineIndexBuild::estimateTotal(0, 1, 0, 10000, false), 1);                   // nothing laid out yet
  EXPECT_EQ(LineIndexBuild::estimateTotal(2000, 2001, 1500000, 3000000, false), 4000);  // product > 2^32
  EXPECT_EQ(LineIndexBuild::estimateTotal(272, 272, 168000, 168000, true), 272);
}

TEST(LineIndexBuildTest, TheLiveEstimateFirmsUpToThePageCount) {
  const std::string text = makeText();
  FakeTxtPager pager(text);
  host_clock::Ticking tick(1);
  LineIndexBuild build(text.size());
  ASSERT_EQ(build.step(pager, 0), LineIndexBuild::Status::Building);
  ASSERT_EQ(build.step(pager, 0), LineIndexBuild::Status::Building);
  EXPECT_EQ(
      build.estimatedTotal(pager.offsets.size()),
      LineIndexBuild::estimateTotal(build.pagesLaidOut(), pager.offsets.size(), build.cursor(), text.size(), false));
  EXPECT_GT(build.estimatedTotal(pager.offsets.size()), static_cast<int>(pager.offsets.size()));
  while (build.step(pager, 0) == LineIndexBuild::Status::Building) {
  }
  EXPECT_EQ(build.estimatedTotal(pager.offsets.size()), static_cast<int>(pager.offsets.size()));
}

// progress.bin holds the byte offset of the page last shown. A page the index does not hold has no offset (the record
// would name the book's start), and while the reader waits for its position the page on screen is not the one it is
// reading.
TEST(IndexWaitTest, OnlyAPageLaidOutAndShownReplacesTheSavedProgress) {
  EXPECT_TRUE(replacesSavedProgress(IndexWait::None, 3, 4));
  EXPECT_TRUE(replacesSavedProgress(IndexWait::NextPage, 3, 4));  // the page shown while a turn waits a slice
  EXPECT_FALSE(replacesSavedProgress(IndexWait::Position, 3, 4));
  EXPECT_FALSE(replacesSavedProgress(IndexWait::None, 4, 4));
  EXPECT_FALSE(replacesSavedProgress(IndexWait::None, -1, 4));
  EXPECT_FALSE(replacesSavedProgress(IndexWait::None, 0, 0));  // an empty file
}

// goToNextPage(): turn, wait one slice for the next page, or open the finished-book flow.
TEST(IndexDecisionTest, AForwardTurnTurnsWaitsForTheBuildOrFinishes) {
  using S = LineIndexBuild::Status;
  EXPECT_EQ(forwardTurn(3, 10, S::Building), ForwardTurn::Turn);
  EXPECT_EQ(forwardTurn(3, 10, S::Complete), ForwardTurn::Turn);
  EXPECT_EQ(forwardTurn(9, 10, S::Building), ForwardTurn::WaitNextPage);  // the last page known: never the end yet
  EXPECT_EQ(forwardTurn(9, 10, S::Complete), ForwardTurn::Finish);
  EXPECT_EQ(forwardTurn(0, 0, S::Complete), ForwardTurn::Finish);  // an empty file
}

// runIndexSlice(): the cache is written once, for a build that reached the end of the text.
TEST(IndexDecisionTest, OnlyACompleteBuildIsSaved) {
  EXPECT_TRUE(savesIndexCache(LineIndexBuild::Status::Complete));
  EXPECT_FALSE(savesIndexCache(LineIndexBuild::Status::Building));
  EXPECT_FALSE(savesIndexCache(LineIndexBuild::Status::Failed));
}

// runIndexSlice() settles the wait after each slice from resolveReadTarget(), which counts the index as complete once
// the build has ended (cursor = file size, complete), as the activity passes it.
TEST(IndexDecisionTest, APositionWaitEndsOnceItsPageIsKnown) {
  using S = LineIndexBuild::Status;
  const std::vector<size_t> offsets{0, 100, 200};
  // Building, the target beyond the bytes laid out: the popup stays.
  int resolved = resolveReadTarget(LineReadTarget::atOffset(5000), offsets, 250, false);
  IndexWaitSettle s = settleIndexWait(IndexWait::Position, resolved, 0, 5000, S::Building);
  EXPECT_EQ(s.wait, IndexWait::Position);
  EXPECT_EQ(s.page, -1);
  EXPECT_FALSE(s.turn);
  // Building, the target laid out: shown.
  resolved = resolveReadTarget(LineReadTarget::atOffset(150), offsets, 250, false);
  s = settleIndexWait(IndexWait::Position, resolved, 0, 150, S::Building);
  EXPECT_EQ(s.wait, IndexWait::None);
  EXPECT_EQ(s.page, 1);
  // A build that failed at byte 250 ended: the target clamps to the last page known, and the popup goes.
  resolved = resolveReadTarget(LineReadTarget::atOffset(5000), offsets, 10000, true);
  s = settleIndexWait(IndexWait::Position, resolved, 0, 5000, S::Failed);
  EXPECT_EQ(s.wait, IndexWait::None);
  EXPECT_EQ(s.page, 2);
  // A starred page beyond a build that ended: the last page.
  resolved = resolveReadTarget(LineReadTarget::atPage(40), offsets, 10000, true);
  EXPECT_EQ(settleIndexWait(IndexWait::Position, resolved, 0, 40, S::Complete).page, 2);
  // An empty file: its build completes at once with no page, and the wait ends on page 0 ("Empty file").
  resolved = resolveReadTarget(LineReadTarget::atOffset(0), {}, 0, true);
  s = settleIndexWait(IndexWait::Position, resolved, 0, 0, S::Complete);
  EXPECT_EQ(s.wait, IndexWait::None);
  EXPECT_EQ(s.page, 0);
}

TEST(IndexDecisionTest, ANextPageWaitTurnsOnceThePageIsLaidOutOrTheBuildIsComplete) {
  using S = LineIndexBuild::Status;
  const std::vector<size_t> offsets{0, 100, 200};
  // Page 3 not laid out yet: the turn still waits.
  int resolved = resolveReadTarget(LineReadTarget::atPage(3), offsets, 250, false);
  IndexWaitSettle s = settleIndexWait(IndexWait::NextPage, resolved, 2, 3, S::Building);
  EXPECT_EQ(s.wait, IndexWait::NextPage);
  EXPECT_FALSE(s.turn);
  // Laid out: turn.
  const std::vector<size_t> more{0, 100, 200, 300};
  resolved = resolveReadTarget(LineReadTarget::atPage(3), more, 350, false);
  s = settleIndexWait(IndexWait::NextPage, resolved, 2, 3, S::Building);
  EXPECT_EQ(s.wait, IndexWait::None);
  EXPECT_EQ(s.page, -1);
  EXPECT_TRUE(s.turn);
  // The build completed at page 2: the turn goes ahead and finds the end (forwardTurn: Finish).
  resolved = resolveReadTarget(LineReadTarget::atPage(3), offsets, 10000, true);
  s = settleIndexWait(IndexWait::NextPage, resolved, 2, 3, S::Complete);
  EXPECT_EQ(s.wait, IndexWait::None);
  EXPECT_TRUE(s.turn);
  // The reader turned back meanwhile: the owed turn is dropped.
  s = settleIndexWait(IndexWait::NextPage, 3, 1, 3, S::Building);
  EXPECT_EQ(s.wait, IndexWait::None);
  EXPECT_FALSE(s.turn);
}

TEST(IndexDecisionTest, NoWaitNothingToSettle) {
  const IndexWaitSettle s = settleIndexWait(IndexWait::None, 4, 2, 0, LineIndexBuild::Status::Building);
  EXPECT_EQ(s.wait, IndexWait::None);
  EXPECT_EQ(s.page, -1);
  EXPECT_FALSE(s.turn);
}

// A build that failed (a read error; a Markdown line longer than the heap's largest block, on every open of a C3)
// leaves an index that stops short of the book. It serves the session, but it is not the book: no last page, so no
// finished-book flow, which would mark the book finished.
TEST(IndexDecisionTest, ACutShortIndexHasNoLastPage) {
  using S = LineIndexBuild::Status;
  EXPECT_EQ(forwardTurn(2, 3, S::Failed), ForwardTurn::Stay);
  EXPECT_EQ(forwardTurn(1, 3, S::Failed), ForwardTurn::Turn);
  // The forward turn a failure settles: its page was never laid out, so the wait ends with no turn.
  const std::vector<size_t> offsets{0, 100, 200};
  int resolved = resolveReadTarget(LineReadTarget::atPage(3), offsets, 10000, true);
  IndexWaitSettle s = settleIndexWait(IndexWait::NextPage, resolved, 2, 3, S::Failed);
  EXPECT_EQ(s.wait, IndexWait::None);
  EXPECT_FALSE(s.turn);
  // A page the failing slice laid out before it failed is turned to.
  const std::vector<size_t> more{0, 100, 200, 300};
  resolved = resolveReadTarget(LineReadTarget::atPage(3), more, 10000, true);
  s = settleIndexWait(IndexWait::NextPage, resolved, 2, 3, S::Failed);
  EXPECT_EQ(s.wait, IndexWait::None);
  EXPECT_TRUE(s.turn);
}

// Nor is its page count exact: the status bar keeps the "~" and the estimate, and no progress record says 100 % (Home
// and the Library read it) until an index is complete.
TEST(IndexDecisionTest, OnlyACompleteIndexHasAnExactCountAndAHundredPercent) {
  using S = LineIndexBuild::Status;
  EXPECT_TRUE(pageCountIsEstimate(S::Building));
  EXPECT_TRUE(pageCountIsEstimate(S::Failed));
  EXPECT_FALSE(pageCountIsEstimate(S::Complete));
  EXPECT_EQ(recordedPercent(100, S::Failed), 99);
  EXPECT_EQ(recordedPercent(100, S::Building), 99);
  EXPECT_EQ(recordedPercent(57, S::Failed), 57);
  EXPECT_EQ(recordedPercent(100, S::Complete), 100);
}

TEST(LineIndexBuildTest, AFailedBuildStillEstimatesTheBook) {
  ScriptedPager pager(2, -1);
  LineIndexBuild build(10000);
  ASSERT_EQ(build.step(pager, UINT32_MAX), LineIndexBuild::Status::Failed);
  EXPECT_EQ(build.estimatedTotal(pager.offsets.size()), 1000);  // 2 pages in the first 20 bytes of 10,000
}

// Asking for the ToC: it waits for a build, opens on a complete index with headings, and never opens on an index cut
// short, on the first press after the failure or any later one.
TEST(IndexDecisionTest, TheTocNeverOpensOnACutShortIndex) {
  using S = LineIndexBuild::Status;
  EXPECT_EQ(tocPress(S::Building, false), TocPress::WaitForIndex);
  EXPECT_EQ(tocPress(S::Building, true), TocPress::WaitForIndex);
  EXPECT_EQ(tocPress(S::Complete, true), TocPress::Open);
  EXPECT_EQ(tocPress(S::Complete, false), TocPress::Nothing);
  // The second press after a wait ended in Failed: headings found, still no ToC.
  EXPECT_EQ(tocPress(S::Failed, true), TocPress::Refuse);
  EXPECT_EQ(tocPress(S::Failed, false), TocPress::Refuse);
}
