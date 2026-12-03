// ReaderBuildSlice: whether a build slice may start on the loop task, the decision apart from the lock, the panel and
// the buttons that feed it.
#include <gtest/gtest.h>

#include "ReaderBuildSliceGate.h"

namespace {

using InputFirst::Press;
using InputFirst::Work;
using ReaderBuildSlice::mayStart;
using ReaderBuildSlice::wouldRun;

Press held() {
  Press p;
  p.gestureOpen = true;
  return p;
}

Press turn() {
  Press p;
  p.turnWaiting = true;
  return p;
}

}  // namespace

TEST(ReaderBuildSliceTest, ASliceStartsWithTheLockFreeAndNoRefreshInItsWay) {
  const Press none;
  EXPECT_TRUE(mayStart(false, false, Work::ChapterBehindPage, none));
  EXPECT_TRUE(mayStart(false, false, Work::ChapterForPage, none));
  EXPECT_FALSE(mayStart(true, false, Work::ChapterForPage, none));  // a render pass holds the lock
  EXPECT_FALSE(mayStart(false, true, Work::ChapterForPage, none));  // a refresh holds the card's bus
  EXPECT_FALSE(mayStart(true, true, Work::ChapterBehindPage, none));
}

TEST(ReaderBuildSliceTest, APressHoldsOnlyTheSlicesNobodyWaitsOn) {
  EXPECT_FALSE(mayStart(false, false, Work::ChapterBehindPage, held()));
  EXPECT_FALSE(mayStart(false, false, Work::LookAhead, held()));
  EXPECT_TRUE(mayStart(false, false, Work::ChapterForPage, held()));   // the reader waits on this one
  EXPECT_FALSE(mayStart(false, false, Work::ChapterForPage, turn()));  // a turn waits for the lock: it goes first
}

// skipLoopDelay(): the loop runs fast only while a slice could start. A refresh is read under the lock, so the hint
// does not ask it.
TEST(ReaderBuildSliceTest, TheLoopHintAsksTheLockAndThePress) {
  const Press none;
  EXPECT_TRUE(wouldRun(false, Work::ChapterBehindPage, none));
  EXPECT_FALSE(wouldRun(true, Work::ChapterBehindPage, none));
  EXPECT_FALSE(wouldRun(false, Work::ChapterBehindPage, held()));
  EXPECT_TRUE(wouldRun(false, Work::ChapterForPage, held()));
  EXPECT_FALSE(wouldRun(false, Work::ChapterForPage, turn()));
}
