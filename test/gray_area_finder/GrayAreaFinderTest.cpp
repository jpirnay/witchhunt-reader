#include <GrayAreaFinder.h>
#include <gtest/gtest.h>

#include <functional>
#include <vector>

namespace {

// A page of gray marks, the left pixel in the high bit of its byte, row by row through the finder.
bool finds(const int width, const int height, const std::function<bool(int, int)>& gray) {
  GrayAreaFinder finder;
  std::vector<uint8_t> row((width + 7) / 8);
  for (int y = 0; y < height; y++) {
    std::fill(row.begin(), row.end(), 0);
    for (int x = 0; x < width; x++) {
      if (gray(x, y)) row[x / 8] |= 0x80 >> (x % 8);
    }
    finder.addRow(row.data(), width);
  }
  return finder.found();
}

TEST(GrayAreaFinder, EmptyPage) {
  EXPECT_FALSE(finds(540, 960, [](int, int) { return false; }));
}

TEST(GrayAreaFinder, GrayPageAndGrayBar) {
  EXPECT_TRUE(finds(540, 960, [](int, int) { return true; }));
  EXPECT_TRUE(finds(540, 960, [](int, int y) { return y >= 480 && y < 720; }));
}

// A picture of a quarter of the page, dithered so that two pixels of three are gray, where no square begins.
TEST(GrayAreaFinder, DitheredPictureOffTheGrid) {
  EXPECT_TRUE(
      finds(540, 960, [](int x, int y) { return x >= 101 && x < 371 && y >= 333 && y < 813 && (x + y) % 3 != 0; }));
}

// The page's last rows are fewer than a square has.
TEST(GrayAreaFinder, AreaAtTheEndOfThePage) {
  EXPECT_TRUE(finds(480, 800, [](int, int y) { return y >= 760; }));
}

// Text stays below: gray edges on every third pixel are more than the smallest readable print has.
TEST(GrayAreaFinder, TextIsNoArea) {
  EXPECT_FALSE(finds(540, 960, [](int x, int y) { return (x + y) % 3 == 0; }));
}

// Rules and frames: a gray line of a few pixels across the page.
TEST(GrayAreaFinder, LinesAreNoArea) {
  EXPECT_FALSE(finds(540, 960, [](int x, int y) { return y % 64 < 12 || x % 64 < 12; }));
}

// A page wider than any panel here is read as far as the finder reaches.
TEST(GrayAreaFinder, WiderThanItsReach) {
  EXPECT_FALSE(finds(1200, 128, [](int x, int) { return x >= 960; }));
}

}  // namespace
