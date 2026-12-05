// The hygiene debt (lib/GfxRenderer/RefreshPolicy.h): what a FAST weighs, and when an owed clean is paid.
// Spec: docs/superpowers/specs/2026-12-02-refresh-policy-design.md, 6.1-6.2.
#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

#include "RefreshPolicy.h"

using namespace refresh;

// 8x2 panel, 2 bytes per frame; 1 = white.
TEST(CountLeavingBlack, Normal) {
  uint8_t a[2] = {0x00, 0xFF}, b[2] = {0x0F, 0xFF};
  EXPECT_EQ(countLeavingBlack(a, b, 2, false), 4u);
}

TEST(CountLeavingBlack, Inverted) {
  uint8_t a[2] = {0xFF, 0x00}, b[2] = {0xF0, 0x00};
  EXPECT_EQ(countLeavingBlack(a, b, 2, true), 4u);
}

TEST(CountLeavingBlack, BlackArrivingIsNotCounted) {
  uint8_t a[2] = {0xFF, 0xFF}, b[2] = {0x00, 0x00};
  EXPECT_EQ(countLeavingBlack(a, b, 2, false), 0u);
}

TEST(CountLeavingBlack, OddLengthTail) {
  uint8_t a[5] = {0, 0, 0, 0, 0}, b[5] = {0, 0, 0, 0, 0x01};
  EXPECT_EQ(countLeavingBlack(a, b, 5, false), 1u);
}

TEST(CountLeavingBlack, WordsAndTailTogether) {
  // 9 bytes: two 32-bit words and a tail byte, every pixel black before and white after.
  uint8_t a[9] = {}, b[9];
  for (auto& v : b) v = 0xFF;
  EXPECT_EQ(countLeavingBlack(a, b, 9, false), 72u);
  EXPECT_EQ(countLeavingBlack(b, a, 9, true), 72u);
}

namespace {
// A frame of pseudo-random bytes (a fixed LCG, so every run sees the same frames).
std::vector<uint8_t> noise(const size_t n, uint32_t seed) {
  std::vector<uint8_t> out(n);
  for (auto& v : out) {
    seed = seed * 1103515245u + 12345u;
    v = static_cast<uint8_t>(seed >> 16);
  }
  return out;
}

uint32_t leavingBlackBitByBit(const uint8_t* shown, const uint8_t* next, const size_t bytes, const bool inverted) {
  uint32_t count = 0;
  for (size_t i = 0; i < bytes; i++) {
    for (int bit = 0; bit < 8; bit++) {
      const bool wasWhite = (shown[i] >> bit) & 1, isWhite = (next[i] >> bit) & 1;
      count += inverted ? (wasWhite && !isWhite) : (!wasWhite && isWhite);
    }
  }
  return count;
}
}  // namespace

TEST(CountLeavingBlack, MatchesABitByBitCountAtEveryAlignment) {
  const auto a = noise(1031, 7), b = noise(1031, 11);
  for (const size_t offset : {0, 1, 2, 3}) {
    for (const bool inverted : {false, true}) {
      EXPECT_EQ(countLeavingBlack(a.data() + offset, b.data() + offset, 1021, inverted),
                leavingBlackBitByBit(a.data() + offset, b.data() + offset, 1021, inverted))
          << "offset " << offset << " inverted " << inverted;
    }
  }
}

TEST(CountLeavingBlackRows, EveryRowIsTheExactCount) {
  const auto a = noise(99 * 8, 3), b = noise(99 * 8, 5);  // 8 rows as wide as the X3's (99 bytes)
  EXPECT_EQ(countLeavingBlackRows(a.data(), b.data(), 99, 8, false, 1),
            countLeavingBlack(a.data(), b.data(), 99 * 8, false));
}

TEST(CountLeavingBlackRows, EverySecondRowScalesUp) {
  // Only the even rows change: sampling them and doubling counts each changed row twice.
  std::vector<uint8_t> a(10 * 6, 0x00), b(10 * 6, 0x00);
  for (size_t row = 0; row < 6; row += 2) b[row * 10 + 3] = 0x0F;  // 4 pixels leave black on each even row
  EXPECT_EQ(countLeavingBlackRows(a.data(), b.data(), 10, 6, false, 2), 3u * 4u * 2u);
  EXPECT_EQ(countLeavingBlackRows(a.data(), b.data(), 10, 6, false, 1), 3u * 4u);
}

TEST(PagesFromCount, OnePageAtTheCalibratedCount) {
  EXPECT_EQ(pagesFromCount(6554, 65536, 6554), kOnePage);  // 10 %
}

TEST(PagesFromCount, Uncalibrated) {
  EXPECT_EQ(pagesFromCount(1, 65536, 0), kOnePage);
  EXPECT_EQ(pagesFromCount(0, 65536, 0), 0u);
}

TEST(PagesFromCount, Saturates) { EXPECT_EQ(pagesFromCount(UINT32_MAX, 1, 1), UINT32_MAX); }

TEST(RefreshDebt, BootOwes) {
  RefreshDebt d;
  d.setBudgetPages(15);
  d.markCheckpoint();
  EXPECT_EQ(d.onFast(0, FastFrame::Screen), Ship::Clean);
}

TEST(RefreshDebt, FourteenPagesThenClean) {
  RefreshDebt d;
  d.setBudgetPages(15);
  d.onClean();
  for (int i = 0; i < 14; i++) {
    d.markCheckpoint();
    EXPECT_EQ(d.onFast(kOnePage, FastFrame::Screen), Ship::Fast);
  }
  d.markCheckpoint();
  EXPECT_EQ(d.onFast(kOnePage, FastFrame::Screen), Ship::Clean);
}

TEST(RefreshDebt, NeverPaysWithoutCheckpoint) {
  RefreshDebt d;
  d.setBudgetPages(2);
  d.onClean();
  for (int i = 0; i < 10; i++) EXPECT_EQ(d.onFast(kOnePage, FastFrame::Screen), Ship::Fast);
  EXPECT_TRUE(d.cleanOwed(0));
}

TEST(RefreshDebt, OwedCleanPaidAtNextCheckpoint) {
  RefreshDebt d;
  d.setBudgetPages(2);
  d.onClean();
  d.onFast(3 * kOnePage, FastFrame::Screen);
  d.markCheckpoint();
  EXPECT_EQ(d.onFast(0, FastFrame::Screen), Ship::Clean);
  EXPECT_EQ(d.debt(), 0u);
}

TEST(RefreshDebt, HeldFrameNeitherPaysNorClearsCheckpoint) {
  RefreshDebt d;
  d.setBudgetPages(1);
  d.onClean();
  d.onFast(kOnePage, FastFrame::Screen);
  d.markCheckpoint();
  EXPECT_EQ(d.onFast(0, FastFrame::Held), Ship::Fast);
  EXPECT_TRUE(d.checkpointPending());
  EXPECT_EQ(d.onFast(0, FastFrame::Screen), Ship::Clean);
}

TEST(RefreshDebt, CheckpointSurvivesUntilAFrameShips) {
  RefreshDebt d;
  d.setBudgetPages(15);
  d.markCheckpoint();
  EXPECT_TRUE(d.checkpointPending());
}

TEST(RefreshDebt, CheckpointWithNothingOwedShipsFastAndIsUsedUp) {
  RefreshDebt d;
  d.setBudgetPages(15);
  d.onClean();
  d.markCheckpoint();
  EXPECT_EQ(d.onFast(kOnePage, FastFrame::Screen), Ship::Fast);
  EXPECT_FALSE(d.checkpointPending());
  EXPECT_EQ(d.debt(), kOnePage);
}

TEST(RefreshDebt, ExplicitFastOverrideKeepsCheckpoint) {  // the renderer passes mayPay=false for an override FAST
  RefreshDebt d;
  d.setBudgetPages(1);
  d.onClean();
  d.onFast(kOnePage, FastFrame::Screen);
  d.markCheckpoint();
  EXPECT_EQ(d.onFast(0, FastFrame::Held), Ship::Fast);
  EXPECT_TRUE(d.checkpointPending());
}

TEST(RefreshDebt, ZeroBudgetNeverPays) {
  RefreshDebt d;
  d.setBudgetPages(0);
  d.onFast(100 * kOnePage, FastFrame::Screen);
  d.markCheckpoint();
  EXPECT_EQ(d.onFast(kOnePage, FastFrame::Screen), Ship::Fast);
  EXPECT_FALSE(d.cleanOwed(UINT32_MAX));
}

TEST(RefreshDebt, WakePageGetsNoSecondClean) {
  for (uint8_t budget = 2; budget <= 60; budget++) {
    RefreshDebt d;
    d.setBudgetPages(budget);
    d.onClean();  // the wake's HALF
    d.markCheckpoint();
    EXPECT_EQ(d.onFast(kOnePage, FastFrame::Screen), Ship::Fast) << int(budget);  // the reader's first frame
  }
}

TEST(RefreshDebt, CleanResetsAndConsumesCheckpoint) {
  RefreshDebt d;
  d.setBudgetPages(15);
  d.markCheckpoint();
  d.onClean();
  EXPECT_EQ(d.debt(), 0u);
  EXPECT_FALSE(d.checkpointPending());
}

TEST(RefreshDebt, SaturatesInsteadOfWrapping) {
  RefreshDebt d;
  d.setBudgetPages(60);
  d.onClean();
  d.onFast(UINT32_MAX - 1, FastFrame::Screen);
  d.onFast(kOnePage, FastFrame::Screen);
  EXPECT_EQ(d.debt(), UINT32_MAX);
}

TEST(RefreshDebt, WeightMattersOnlyWhileNothingIsOwed) {
  RefreshDebt d;
  d.setBudgetPages(2);
  d.onClean();
  EXPECT_TRUE(d.weightMatters());
  d.onFast(2 * kOnePage, FastFrame::Held);
  EXPECT_FALSE(d.weightMatters());
  d.setBudgetPages(0);
  EXPECT_FALSE(d.weightMatters());  // nothing is ever owed, so nothing needs weighing
}

// A reader's page pays nothing until one reader resolver decides its mode (PR 3): the reader chose FAST before it drew,
// and its own cadence would clean again a page later. It still uses a pending checkpoint up, so an overlay opened next
// does not pay it.
TEST(RefreshDebt, AReaderPageUsesTheCheckpointUpWithoutPaying) {
  RefreshDebt d;
  d.setBudgetPages(2);
  d.onClean();
  d.onFast(3 * kOnePage, FastFrame::Screen);  // a clean is owed, no checkpoint yet
  d.markCheckpoint();                         // back in the book from its menu
  EXPECT_EQ(d.onFast(kOnePage, FastFrame::Page), Ship::Fast);
  EXPECT_FALSE(d.checkpointPending());
  EXPECT_EQ(d.debt(), 4 * kOnePage);
}

TEST(FastFrameKind, FromWhatTheRendererKnows) {
  // fastFrameKind(overridden, held, counted, readerPage)
  EXPECT_EQ(fastFrameKind(false, false, true, false), FastFrame::Screen);
  EXPECT_EQ(fastFrameKind(false, false, true, true), FastFrame::Page);
  EXPECT_EQ(fastFrameKind(true, false, true, false), FastFrame::Held);    // an explicit mode
  EXPECT_EQ(fastFrameKind(true, false, true, true), FastFrame::Held);     // an explicit mode in a reader
  EXPECT_EQ(fastFrameKind(false, true, true, true), FastFrame::Held);     // a popup in a reader
  EXPECT_EQ(fastFrameKind(false, true, true, false), FastFrame::Held);    // a popup on a screen
  EXPECT_EQ(fastFrameKind(false, false, false, false), FastFrame::Held);  // the minute tick
}

// ---- Pictures leaving the glass ----------------------------------------------------------------------------------
// FAST's residue of a picture shows after one refresh, far below any budget (X3, 2026-12-05: Home's cover on Settings
// with the debt at 10.6 of 20 pages; a `_half` at that transition left nothing). So a checkpoint frame pays when a
// picture on the glass is not drawn over again.

TEST(PanelBox, UniteAndContain) {
  PanelBox a{10, 10, 20, 20}, b{40, 0, 10, 10};
  PanelBox u = a;
  u.unite(b);
  EXPECT_EQ(u.x, 10);
  EXPECT_EQ(u.y, 0);
  EXPECT_EQ(u.w, 40);
  EXPECT_EQ(u.h, 30);
  EXPECT_TRUE(u.contains(a));
  EXPECT_TRUE(u.contains(b));
  EXPECT_FALSE(a.contains(u));
  EXPECT_TRUE(a.contains(PanelBox{}));  // nothing is inside anything
  EXPECT_FALSE(PanelBox{}.contains(a));
  PanelBox e;
  e.unite(a);
  EXPECT_EQ(e.x, 10);
  EXPECT_EQ(e.w, 20);
}

TEST(PictureTrail, NothingOnTheGlassNothingLeaves) {
  PictureTrail t;
  EXPECT_FALSE(t.leaving());
  t.onShipped(false);
  EXPECT_FALSE(t.leaving());
}

TEST(PictureTrail, APictureLeavesWhenTheNextFrameHasNone) {
  PictureTrail t;
  t.onPicture({0, 100, 200, 300});  // Home's cover
  t.onShipped(false);
  t.onNewFrame();  // Settings clears the screen and draws no picture
  EXPECT_TRUE(t.leaving());
}

TEST(PictureTrail, TheSamePictureRedrawnDoesNotLeave) {
  PictureTrail t;
  t.onPicture({0, 100, 200, 300});
  t.onShipped(false);
  t.onNewFrame();  // an overlay closes and Home draws its cover again
  t.onPicture({0, 100, 200, 300});
  EXPECT_FALSE(t.leaving());
}

TEST(PictureTrail, ARegionThatHoldsThePictureDoesNotLeave) {
  PictureTrail t;
  t.onPicture({16, 100, 200, 300});
  t.onShipped(false);
  t.onNewFrame();
  t.onPicture({0, 90, 480, 320});  // the cover band pasted back from a cache
  EXPECT_FALSE(t.leaving());
}

TEST(PictureTrail, APictureElsewhereStillLeaves) {
  PictureTrail t;
  t.onPicture({0, 100, 200, 300});  // Home's cover
  t.onShipped(false);
  t.onNewFrame();
  t.onPicture({250, 50, 200, 300});  // Book Info's cover, somewhere else
  EXPECT_TRUE(t.leaving());
}

TEST(PictureTrail, FastFramesKeepEveryPictureSinceTheClean) {
  PictureTrail t;
  t.onPicture({0, 0, 100, 100});
  t.onShipped(false);
  t.onNewFrame();  // a frame without it: its residue is still on the glass
  t.onShipped(false);
  t.onNewFrame();
  EXPECT_TRUE(t.leaving());
}

TEST(PictureTrail, ACleanLeavesOnlyWhatItShipped) {
  PictureTrail t;
  t.onPicture({0, 0, 100, 100});
  t.onShipped(false);
  t.onNewFrame();
  t.onShipped(true);  // a clean of a frame without pictures takes the residue away
  t.onNewFrame();
  EXPECT_FALSE(t.leaving());
  t.onPicture({0, 0, 100, 100});
  t.onShipped(true);  // a clean that shows a picture leaves it on the glass
  t.onNewFrame();
  EXPECT_TRUE(t.leaving());
}

TEST(PictureTrail, APatchedFrameKeepsItsPicture) {
  PictureTrail t;
  t.onPicture({0, 0, 100, 100});
  t.onShipped(false);
  // No onNewFrame(): the next frame patches the one shown (syncWriteBufferFromDisplayed), so the picture is in it, and
  // a clean of it leaves the picture on the glass.
  t.onShipped(true);
  EXPECT_FALSE(t.leaving());
  t.onNewFrame();  // the next screen draws no picture
  EXPECT_TRUE(t.leaving());
}

TEST(RefreshDebt, APictureLeavingPaysAtACheckpointWithNothingOwed) {
  RefreshDebt d;
  d.setBudgetPages(20);
  d.onClean();
  d.markCheckpoint();
  EXPECT_EQ(d.onFast(kOnePage, FastFrame::Screen, /*pictureLeaving=*/true), Ship::Clean);
  EXPECT_EQ(d.debt(), 0u);
}

TEST(RefreshDebt, APictureLeavingNeverPaysWithoutACheckpoint) {
  RefreshDebt d;
  d.setBudgetPages(20);
  d.onClean();
  EXPECT_EQ(d.onFast(kOnePage, FastFrame::Screen, true), Ship::Fast);  // a carousel move
}

TEST(RefreshDebt, APictureLeavingDoesNotMakeAPopupOrAReaderPagePay) {
  RefreshDebt d;
  d.setBudgetPages(20);
  d.onClean();
  d.markCheckpoint();
  EXPECT_EQ(d.onFast(0, FastFrame::Held, true), Ship::Fast);
  EXPECT_TRUE(d.checkpointPending());
  EXPECT_EQ(d.onFast(kOnePage, FastFrame::Page, true), Ship::Fast);
}

TEST(RefreshDebt, APictureLeavingPaysEvenWithAZeroBudget) {
  // Refresh Frequency 0 turns the debt off, not the picture rule: that has its own setting.
  RefreshDebt d;
  d.setBudgetPages(0);
  d.markCheckpoint();
  EXPECT_EQ(d.onFast(kOnePage, FastFrame::Screen, true), Ship::Clean);
}
