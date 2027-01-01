// The lines beside a floated picture. Each is broken for a row that stands where it would if every line above it were
// as tall as the block's; the page puts it under the lines it really has. What has to hold where they are not that
// tall:
//   1. No line stands on a picture, and none passes the edge of the text area.
//   2. Lines beside the float still begin right of it, and the ones below it have the whole width.
//   3. So it is where the float reaches to the foot of the page, at any height of the page.
#include <algorithm>

#include "PlacedChapter.h"

namespace {

struct FloatLines : PlacedChapter {
  static std::string chapter(const int pictureHeight, const std::string& size) {
    std::string small;
    for (int i = 0; i < 9; ++i) small += "The quick brown fox jumps over the lazy dog. ";
    return "<div style=\"float:left;width:60px\"><img src=\"a.png\" alt=\"A\" width=\"60\" height=\"" +
           std::to_string(pictureHeight) + "\"/></div><p style=\"text-indent:0\">Normal words open it. " +
           "<span style=\"font-size:" + size + "\">" + small + "</span></p>";
  }

  void expectClear(const std::string& what) {
    for (const Placed& line : lines) {
      EXPECT_LE(line.x + line.width, profile.viewportWidth) << what << ": \"" << line.name << "\" at y " << line.y;
      for (const Placed& picture : pictures) {
        if (line.page != picture.page) continue;
        const bool beside = line.y < picture.y + picture.height && line.y + line.textHeight > picture.y;
        if (beside) EXPECT_GE(line.x, picture.x + picture.width) << what << ": \"" << line.name << "\" at y " << line.y;
      }
    }
  }
};

TEST_F(FloatLines, LowerThanTheBlocksStayClearOfIt) {
  profile.viewportWidth = 293;
  profile.viewportHeight = 475;
  for (const char* size : {"60%", "75%", "90%", "100%", "130%"}) {
    shown(chapter(120, size));
    ASSERT_EQ(1u, pictures.size()) << size;
    ASSERT_GT(lines.size(), 8u) << size;
    expectClear(size);
    const int right = pictures[0].x + pictures[0].width;
    EXPECT_GT(std::count_if(lines.begin(), lines.end(), [&](const Placed& line) { return line.x >= right; }), 3)
        << size << ": lines stand beside it";
    EXPECT_EQ(0, lines.back().x) << size << ": and below it they begin at the edge";
  }
}

TEST_F(FloatLines, StayClearOfAFloatAtThePagesFoot) {
  profile.viewportWidth = 293;
  int beside = 0;
  for (int height = 190; height < 250; ++height) {
    profile.viewportHeight = static_cast<uint16_t>(height);
    shown(chapter(180, "75%"));
    ASSERT_EQ(1u, pictures.size()) << height;
    beside += pictures[0].height > height - 24;
    expectClear("page height " + std::to_string(height));
  }
  EXPECT_GT(beside, 0) << "on some of these pages the picture leaves no room for a line below it";
}

}  // namespace
