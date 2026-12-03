#include <Arduino.h>
#include <MdHeadingScan.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "LineIndexBuild.h"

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

TEST(IndexWaitTest, OnlyAPositionWaitShowsThePopup) {
  EXPECT_FALSE(showsIndexPopup(IndexWait::None));
  EXPECT_FALSE(showsIndexPopup(IndexWait::NextPage));
  EXPECT_TRUE(showsIndexPopup(IndexWait::Position));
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
