// BuildThroughGate: whether Background-B may build the next chapter through page turns on a panel.
#include <gtest/gtest.h>

#include <cstdint>

#include "activities/reader/BuildThroughGate.h"

namespace {

using BuildThroughGate::keepsFastRefresh;
using BuildThroughGate::mayBegin;
using BuildThroughGate::OwedGray;
using BuildThroughGate::owedGray;
using BuildThroughGate::OwedGrayState;
using BuildThroughGate::Panel;
using BuildThroughGate::seedsRed;

Panel panel(const bool needsHostFrame, const bool psramArena) {
  Panel p;
  p.fastRefreshNeedsHostFrame = needsHostFrame;
  p.lendsPsramArena = psramArena;
  return p;
}

const Panel kX3 = panel(false, false);        // its controller keeps the frame on screen (DTM1)
const Panel kX4 = panel(true, false);         // FAST diffs against RED, B lends the framebuffer
const Panel kPsramBoard = panel(true, true);  // B lends a PSRAM arena, the framebuffer stays

TEST(BuildThroughGate, TheX3BuildsThroughWithoutASeed) {
  EXPECT_TRUE(keepsFastRefresh(kX3));
  EXPECT_FALSE(seedsRed(kX3, true));  // no RED to seed
  EXPECT_TRUE(mayBegin(kX3, false, 0, 7));
}

// The X4, 2026-11-16: no build-through at all, so at a page every 2.5 s the next chapter was laid out in the
// foreground at every crossing. Its pages keep FAST on the RED that B's borrow seeds.
TEST(BuildThroughGate, TheX4BuildsThroughOnTheRedItsBorrowSeeded) {
  EXPECT_TRUE(keepsFastRefresh(kX4));
  EXPECT_TRUE(seedsRed(kX4, true));
  EXPECT_TRUE(mayBegin(kX4, /*redSeeded=*/true, /*seedFrame=*/41, /*framesShipped=*/41));
}

TEST(BuildThroughGate, TheX4WaitsWhenTheSecondaryNoLongerHoldsTheFrameOnScreen) {
  // An image decode lent the buffer since the page went out: it holds the write buffer's contents.
  EXPECT_FALSE(seedsRed(kX4, false));
  EXPECT_FALSE(mayBegin(kX4, /*redSeeded=*/false, 41, 41));
}

TEST(BuildThroughGate, TheX4WaitsWhenAFrameShippedSinceTheSeed) {
  EXPECT_FALSE(mayBegin(kX4, /*redSeeded=*/true, /*seedFrame=*/41, /*framesShipped=*/42));
}

TEST(BuildThroughGate, ABoardThatLendsAPsramArenaIsLeftOut) {
  EXPECT_FALSE(keepsFastRefresh(kPsramBoard));
  EXPECT_FALSE(seedsRed(kPsramBoard, true));
  EXPECT_FALSE(mayBegin(kPsramBoard, true, 41, 41));
}

// The page left on the panel when the build hands the buffer back: a page of text, AA on, nothing over it.
OwedGrayState textPageBack() {
  OwedGrayState s;
  s.stillOnScreen = true;
  s.antiAliasing = true;
  return s;
}

// X4, 2.53 bench: page 71 of 74 went out during the build-through, the build was done 0.3 s later, and the page stayed
// black and white until the next press 1.3 s after that.
TEST(BuildThroughGateOwedGray, APageOfTextGetsTheGrayPassOnceTheBufferIsBack) {
  EXPECT_EQ(owedGray(textPageBack()), OwedGray::Pass);
}

TEST(BuildThroughGateOwedGray, WaitsWhileTheBufferIsLent) {
  OwedGrayState s = textPageBack();
  s.bufferLent = true;  // the build goes on, or a picture's decode took the buffer from it
  EXPECT_EQ(owedGray(s), OwedGray::Later);
}

TEST(BuildThroughGateOwedGray, WaitsForTheRefreshAnotherPassOrAPress) {
  OwedGrayState s = textPageBack();
  s.busy = true;
  EXPECT_EQ(owedGray(s), OwedGray::Later);
}

TEST(BuildThroughGateOwedGray, NothingOnceThePageIsNoLongerTheFrameOnThePanel) {
  OwedGrayState s = textPageBack();
  s.stillOnScreen = false;  // a turn, a redraw, an overlay: whatever drew since decided the gray itself
  s.bufferLent = true;
  EXPECT_EQ(owedGray(s), OwedGray::Drop);
}

TEST(BuildThroughGateOwedGray, NothingWithAntiAliasingOffOrSomethingOverThePage) {
  OwedGrayState off = textPageBack();
  off.antiAliasing = false;
  EXPECT_EQ(owedGray(off), OwedGray::Drop);
  OwedGrayState bars = textPageBack();
  bars.overPage = true;
  EXPECT_EQ(owedGray(bars), OwedGray::Drop);
}

TEST(BuildThroughGateOwedGray, APageWithPicturesIsDrawnAgain) {
  OwedGrayState s = textPageBack();
  s.hasImages = true;
  EXPECT_EQ(owedGray(s), OwedGray::Redraw);
  s.busy = true;
  EXPECT_EQ(owedGray(s), OwedGray::Later);
}

TEST(BuildThroughGateOwedGray, PlaceholdersAreLeftToTheImageLanesRedraw) {
  OwedGrayState s = textPageBack();
  s.hasImages = true;
  s.placeholders = true;
  EXPECT_EQ(owedGray(s), OwedGray::Drop);
}

}  // namespace
