// Text that goes on after a picture or a rule keeps the indents, the side and the size of the paragraph it is in. It
// was set as a paragraph of its own, at the page's edge.
#include <gtest/gtest.h>

#include <string>

#include "PlacedChapter.h"

namespace {

const std::string kPicture = "<img src=\"tall.png\" alt=\"P\"/>";
const std::string kNext = "<p>next</p>";

struct AfterPicture : PlacedChapter {
  int right(const Placed& line) const { return line.x + line.width; }
  // The place of a paragraph that has no style of its own.
  Placed plain() {
    shown(kNext);
    return lines.at(0);
  }
};

TEST_F(AfterPicture, TextKeepsTheParagraphsIndent) {
  ASSERT_EQ("text/{P}rest/next/",
            shown("<p style=\"margin-left:50px;text-indent:0\">text " + kPicture + " rest</p>" + kNext));
  EXPECT_EQ(50, lines[0].x);
  EXPECT_EQ(50, lines[1].x);
  EXPECT_EQ(plain().x, lines.back().x);
}

TEST_F(AfterPicture, TextKeepsTheParagraphsSide) {
  for (const std::string element : {"p", "div"}) {
    ASSERT_EQ("text/{P}rest/next/", shown("<" + element + " style=\"margin-right:30px;text-align:right\">text " +
                                          kPicture + " rest</" + element + ">" + kNext));
    EXPECT_EQ(profile.viewportWidth - 30, right(lines[0])) << element;
    EXPECT_EQ(right(lines[0]), right(lines[1])) << element;
  }
}

TEST_F(AfterPicture, AHeadingGoesOnInItsSize) {
  const Placed plainLine = plain();
  ASSERT_EQ("Head/{P}rest/next/",
            shown("<h1 style=\"text-align:left;text-indent:0\">Head " + kPicture + " rest</h1>" + kNext));
  EXPECT_GT(lines[0].textHeight, plainLine.textHeight);
  EXPECT_EQ(lines[0].textHeight, lines[1].textHeight);
  EXPECT_EQ(lines[0].x, lines[1].x);
  EXPECT_EQ(plainLine.textHeight, lines[2].textHeight);
}

// It is the paragraph's next line, not its first.
TEST_F(AfterPicture, TextHasNoFirstLineIndent) {
  ASSERT_EQ("text/{P}rest/", shown("<p style=\"text-indent:30px\">text " + kPicture + " rest</p>"));
  EXPECT_EQ(30, lines[0].x);
  EXPECT_EQ(0, lines[1].x);
  ASSERT_EQ("text/{P}{P}rest/", shown("<p style=\"text-indent:30px\">text " + kPicture + kPicture + " rest</p>"));
  EXPECT_EQ(0, lines[1].x);
}

// But the paragraph's first line where the picture opens it.
TEST_F(AfterPicture, TextUnderAPictureThatOpensTheParagraphIsItsFirstLine) {
  const int firstLine = plain().x;
  for (const std::string& pictures : {kPicture, kPicture + kPicture}) {
    shown("<p>" + pictures + "text</p>");
    ASSERT_EQ(1u, lines.size());
    EXPECT_EQ(firstLine, lines[0].x);
    shown("<p style=\"margin-left:50px;text-indent:30px\">" + pictures + "text</p>");
    ASSERT_EQ(1u, lines.size());
    EXPECT_EQ(80, lines[0].x);
  }
}

// Loose text stands in the elements around it, not in the one that closed before it. After a rule or another element it
// is a paragraph, with a paragraph's first line.
TEST_F(AfterPicture, LooseTextStandsInTheElementAroundIt) {
  const int firstLine = plain().x;
  for (const std::string& thing : {kPicture, std::string("<hr/>")}) {
    shown("<div style=\"margin-left:50px\"><p style=\"margin-left:20px;text-indent:0\">text</p>" + thing +
          " rest</div>" + kNext);
    ASSERT_EQ(3u, lines.size()) << thing;
    EXPECT_EQ(70, lines[0].x) << thing;
    EXPECT_EQ(thing == kPicture ? 50 : 50 + firstLine, lines[1].x) << thing;
    shown("<div style=\"margin-left:20px\"><div style=\"margin-left:50px;text-align:right\">" + thing +
          "</div> loose</div>" + kNext);
    ASSERT_EQ(2u, lines.size()) << thing;
    EXPECT_EQ(20 + firstLine, lines[0].x) << thing;
  }
}

TEST_F(AfterPicture, TextAfterARuleKeepsTheIndent) {
  shown("<p style=\"margin-left:50px;text-indent:0\">text <hr/> rest</p>" + kNext);
  ASSERT_EQ(3u, lines.size());
  EXPECT_EQ(50, lines[0].x);
  EXPECT_EQ(50, lines[1].x);
}

// Nor does an empty paragraph lend the next one its first line.
TEST_F(AfterPicture, AnEmptyParagraphsIndentIsItsOwn) {
  const Placed alone = plain();
  shown("<p style=\"text-indent:50px\"></p>" + kNext);
  EXPECT_EQ(alone.x, lines[0].x);
}

// What holds nothing but a picture lends the next paragraph nothing.
TEST_F(AfterPicture, TheNextParagraphTakesNothingOfAPicturesElement) {
  const Placed alone = plain();
  for (const std::string element : {"h1", "p", "div"}) {
    ASSERT_EQ("{P}next/", shown("<" + element + " style=\"margin-left:50px;text-indent:30px;text-align:right;" +
                                "font-size:2em\">" + kPicture + "</" + element + ">" + kNext));
    EXPECT_EQ(alone.x, lines[0].x) << element;
    EXPECT_EQ(alone.textHeight, lines[0].textHeight) << element;
  }
}

}  // namespace
