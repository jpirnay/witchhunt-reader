// Cover for PanelCorners: what a status line keeps clear of a panel's rounded corners, in each orientation.
//
// The EEGO A4's corners are the numbers here: 24 px at the top of its 552x768 portrait frame, 40 px at the bottom.
#include <gtest/gtest.h>

#include "PanelCorners.h"

namespace {

constexpr PanelCorners::Radii kA4 = PanelCorners::portrait(24, 40);

TEST(PanelCorners, SquareCornersTakeNothing) {
  constexpr PanelCorners::Radii square = PanelCorners::portrait(0, 0);
  for (int turns = 0; turns < 4; turns++) {
    const PanelCorners::Radii r = PanelCorners::turned(square, turns);
    for (const int y : {0, 10, 400, 780}) {
      const PanelCorners::Sides sides = PanelCorners::rowClearance(r, 800, y, 20);
      EXPECT_EQ(sides.left, 0);
      EXPECT_EQ(sides.right, 0);
    }
    EXPECT_EQ(PanelCorners::pictureInset(r.bottomLeft), 0);
  }
}

TEST(PanelCorners, LowerPairTakesTheUpperRadiusWhenItHasNone) {
  constexpr PanelCorners::Radii r = PanelCorners::portrait(24, 0);
  EXPECT_EQ(r.bottomLeft, 24);
  EXPECT_EQ(r.bottomRight, 24);
}

TEST(PanelCorners, ARowInTheCornerKeepsItsRadiusFromBothSides) {
  const PanelCorners::Sides top = PanelCorners::rowClearance(kA4, 768, 16, 20);
  EXPECT_EQ(top.left, 24);
  EXPECT_EQ(top.right, 24);
  const PanelCorners::Sides bottom = PanelCorners::rowClearance(kA4, 768, 737, 20);
  EXPECT_EQ(bottom.left, 40);
  EXPECT_EQ(bottom.right, 40);
}

TEST(PanelCorners, ARowPastTheCornerKeepsNothing) {
  for (const int y : {24, 300, 768 - 40 - 20}) {
    const PanelCorners::Sides sides = PanelCorners::rowClearance(kA4, 768, y, 20);
    EXPECT_EQ(sides.left, 0) << y;
    EXPECT_EQ(sides.right, 0) << y;
  }
}

// One pixel row further and it is in: the two ends of the range above.
TEST(PanelCorners, TheCornerStartsWhereItsRadiusEnds) {
  EXPECT_EQ(PanelCorners::rowClearance(kA4, 768, 23, 20).left, 24);
  EXPECT_EQ(PanelCorners::rowClearance(kA4, 768, 768 - 40 - 19, 20).left, 40);
}

// Turned clockwise the portrait bottom is the left edge, so both left corners are the large ones.
TEST(PanelCorners, LandscapeClockwiseHasThePortraitBottomOnTheLeft) {
  constexpr PanelCorners::Radii r = PanelCorners::turned(kA4, 1);
  EXPECT_EQ(r.topLeft, 40);
  EXPECT_EQ(r.bottomLeft, 40);
  EXPECT_EQ(r.topRight, 24);
  EXPECT_EQ(r.bottomRight, 24);
}

TEST(PanelCorners, PortraitInvertedHasThePortraitBottomOnTop) {
  constexpr PanelCorners::Radii r = PanelCorners::turned(kA4, 2);
  EXPECT_EQ(r.topLeft, 40);
  EXPECT_EQ(r.topRight, 40);
  EXPECT_EQ(r.bottomLeft, 24);
  EXPECT_EQ(r.bottomRight, 24);
}

TEST(PanelCorners, LandscapeCounterClockwiseHasThePortraitBottomOnTheRight) {
  constexpr PanelCorners::Radii r = PanelCorners::turned(kA4, 3);
  EXPECT_EQ(r.topLeft, 24);
  EXPECT_EQ(r.bottomLeft, 24);
  EXPECT_EQ(r.topRight, 40);
  EXPECT_EQ(r.bottomRight, 40);
}

// Four different radii, so that a mix-up of left and right cannot pass.
TEST(PanelCorners, ATurnMovesEachCornerToTheNext) {
  constexpr PanelCorners::Radii r = PanelCorners::turned(PanelCorners::Radii{1, 2, 3, 4}, 1);
  EXPECT_EQ(r.topLeft, 4);
  EXPECT_EQ(r.topRight, 1);
  EXPECT_EQ(r.bottomRight, 2);
  EXPECT_EQ(r.bottomLeft, 3);
}

// The picture's own corner is on the arc or inside it: at (inset, inset) from the edges the point is no further from
// the arc's centre than the radius.
TEST(PanelCorners, APictureInTheCornerIsInsideTheArc) {
  for (int radius = 1; radius <= 64; radius++) {
    const int inset = PanelCorners::pictureInset(radius);
    EXPECT_EQ(inset % 8, 0);
    const int d = radius > inset ? radius - inset : 0;
    EXPECT_LE(2 * d * d, radius * radius) << radius;
  }
  EXPECT_EQ(PanelCorners::pictureInset(40), 16);
}

}  // namespace
