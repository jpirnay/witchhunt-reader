#include "components/themes/inx/InxGridGeometry.h"
#include "components/themes/inx/InxTabGeometry.h"

#include <gtest/gtest.h>

TEST(InxGridGeometry, DrawnCellCenterMapsToTheSameIndex) {
  constexpr int x = 20;
  constexpr int y = 60;
  constexpr int width = 420;
  constexpr int height = 560;

  for (int slot = 0; slot < InxGridGeometry::itemsPerPage; ++slot) {
    const auto cell = InxGridGeometry::cellBounds(x, y, width, height, slot);
    const int touchX = cell.x + cell.width / 2;
    const int touchY = cell.y + cell.height / 2;
    EXPECT_EQ(InxGridGeometry::indexFromPoint(x, y, width, height, touchX, touchY, 12, 29), 12 + slot);
  }
}

TEST(InxGridGeometry, InsetsAndGapsDoNotActivateAnAdjacentCell) {
  constexpr int width = 300;
  constexpr int height = 400;
  const auto first = InxGridGeometry::cellBounds(0, 0, width, height, 0);

  EXPECT_EQ(InxGridGeometry::indexFromPoint(0, 0, width, height, first.x - 1, first.y + 5, 0, 12), -1);
  EXPECT_EQ(InxGridGeometry::indexFromPoint(0, 0, width, height, first.x + first.width, first.y + 5, 0, 12), -1);
}

TEST(InxGridGeometry, PartialLastPageRejectsEmptySlots) {
  constexpr int width = 300;
  constexpr int height = 400;
  const auto emptyCell = InxGridGeometry::cellBounds(0, 0, width, height, 4);

  EXPECT_EQ(InxGridGeometry::indexFromPoint(0, 0, width, height, emptyCell.x + 1, emptyCell.y + 1, 12, 14), -1);
}

TEST(InxGridGeometry, RejectsPointsOutsideTheGrid) {
  constexpr int x = 10;
  constexpr int y = 20;
  constexpr int width = 300;
  constexpr int height = 400;

  EXPECT_EQ(InxGridGeometry::indexFromPoint(x, y, width, height, x - 1, 30, 0, 12), -1);
  EXPECT_EQ(InxGridGeometry::indexFromPoint(x, y, width, height, 30, 420, 0, 12), -1);
}

TEST(InxNavigation, EveryPixelInEachTabSegmentMapsToThatTab) {
  constexpr int barX = 10;
  constexpr int barWidth = 401;

  for (int tab = 0; tab < InxTabGeometry::count; ++tab) {
    const int left = barX + (barWidth * tab + InxTabGeometry::count - 1) / InxTabGeometry::count;
    const int right = barX + (barWidth * (tab + 1) + InxTabGeometry::count - 1) / InxTabGeometry::count;
    EXPECT_EQ(InxTabGeometry::indexAt(barX, barWidth, left), tab);
    EXPECT_EQ(InxTabGeometry::indexAt(barX, barWidth, right - 1), tab);
  }
}

TEST(InxNavigation, RejectsPointsOutsideTheTabBar) {
  EXPECT_EQ(InxTabGeometry::indexAt(10, 400, 9), -1);
  EXPECT_EQ(InxTabGeometry::indexAt(10, 400, 410), -1);
  EXPECT_EQ(InxTabGeometry::indexAt(10, 0, 10), -1);
}
