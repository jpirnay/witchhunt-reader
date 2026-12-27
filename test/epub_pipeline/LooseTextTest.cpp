// Text that comes after a block has closed, without a tag of its own (<div><p>a</p> b</div>), is a paragraph of the
// element around it. It ran on in the closed block's last line, in that block's style.
#include <gtest/gtest.h>

#include <string>

#include "PlacedChapter.h"

namespace {

struct LooseText : PlacedChapter {
  int right(const Placed& line) const { return line.x + line.width; }
};

TEST_F(LooseText, StartsALineOfItsOwn) {
  EXPECT_EQ("one/two/", shown("<div><p>one</p> two</div>"));
  EXPECT_EQ("one/two/", shown("<div><div>one</div>two</div>"));
  EXPECT_EQ("one/two/", shown("<p>one</p>two"));
  EXPECT_EQ("Head/two/", shown("<h2>Head</h2>two"));
  EXPECT_EQ("one/two/three/", shown("<div><p>one</p> two<p>three</p></div>"));
  EXPECT_EQ("said/a poet/", shown("<blockquote><p>said</p>a poet</blockquote>"));
  EXPECT_EQ("one/two/", shown("<section><p>one</p></section>two"));
  EXPECT_EQ("one/two/three/", shown("<div>one<div>two</div>three</div>"));
  // What is hidden between them is not what the text comes after.
  EXPECT_EQ("one/two/", shown("<div><p>one</p><div hidden=\"hidden\">42</div>two</div>"));
  EXPECT_EQ("one/two/", shown("<div><p>one</p><p style=\"display:none\">42</p>two</div>"));
}

TEST_F(LooseText, StartsItInAnInlineElementToo) {
  EXPECT_EQ("one/two three/", shown("<div><p>one</p> <b>two</b> three</div>"));
  EXPECT_EQ("one/two/", shown("<div><a href=\"#x\"><div>one</div></a> two</div>"));
  EXPECT_EQ("one/\u2068two\u2069 three/", shown("<div><p>one</p><bdi>two</bdi> three</div>"));  // isolated
  EXPECT_EQ("one/two/three/", shown("<div><p>one</p>two<br/>three</div>"));
}

// Whitespace and what shows nothing start no line, and no line is empty.
TEST_F(LooseText, NothingButSpaceStartsNone) {
  const std::string plain = "<div><p>one</p><p>two</p></div>";
  ASSERT_EQ("one/two/", shown(plain));
  const int step = lines[1].y - lines[0].y;
  for (const std::string between : {" \n ", "\xE2\x80\x8B", "<span> </span>", "<a id=\"x\"></a>"}) {
    ASSERT_EQ("one/two/", shown("<div><p>one</p>" + between + "<p>two</p></div>")) << between;
    EXPECT_EQ(step, lines[1].y - lines[0].y) << between;
  }
}

TEST_F(LooseText, StandsInTheElementAroundIt) {
  ASSERT_EQ("one/two/next/",
            shown("<div style=\"margin-left:50px;text-align:right\"><p style=\"margin-left:20px;text-align:left;"
                  "text-indent:0\">one</p> two</div><p>next</p>"));
  EXPECT_EQ(70, lines[0].x);
  EXPECT_EQ(profile.viewportWidth, right(lines[1]));
  ASSERT_EQ("one/two/", shown("<div style=\"margin-left:50px\"><p style=\"margin-left:20px\">one</p> two</div>"));
  const int loose = lines[1].x;
  ASSERT_EQ("two/", shown("<div style=\"margin-left:50px\"><p>two</p></div>"));
  EXPECT_EQ(lines[0].x, loose);  // with a paragraph's first line
}

TEST_F(LooseText, DoesNotTakeTheHeadingsSize) {
  shown("<p>plain</p>");
  const int plain = lines.at(0).textHeight;
  ASSERT_EQ("Head/two/", shown("<div><h1>Head</h1>two</div>"));
  EXPECT_GT(lines[0].textHeight, plain);
  EXPECT_EQ(plain, lines[1].textHeight);
  // But that of a heading it is in.
  ASSERT_EQ("Head/two/", shown("<h1><div>Head</div>two</h1>"));
  EXPECT_EQ(lines[0].textHeight, lines[1].textHeight);
}

TEST_F(LooseText, HasTheClosedBlocksSpaceAboveIt) {
  ASSERT_EQ("one/two/", shown("<div><p style=\"margin-bottom:40px\">one</p><p>two</p></div>"));
  const int step = lines[1].y - lines[0].y;
  ASSERT_EQ("one/two/", shown("<div><p style=\"margin-bottom:40px\">one</p>two</div>"));
  EXPECT_EQ(step, lines[1].y - lines[0].y);
}

// The text beside a float, and in the line of a block that is shown in one, goes on in it.
TEST_F(LooseText, GoesOnBesideWhatStaysInTheLine) {
  EXPECT_EQ("one two/", shown("<div><div style=\"float:left\">one</div> two</div>"));
  EXPECT_EQ("one two/", shown("<div><p style=\"display:inline\">one</p> two</div>"));
  EXPECT_EQ("one two three/", shown("<div><p style=\"display:inline\">one</p> <i>two</i> three</div>"));
}

// A grid's cell is one paragraph, of whatever blocks.
TEST_F(LooseText, StaysInTheCellsParagraph) {
  EXPECT_EQ("one two|x/", shown("<table><tr><td><p>one</p> two</td><td>x</td></tr></table>"));
}

// An empty block is there already after a rule or a table: nothing is added.
TEST_F(LooseText, FollowsARuleOrATableAsItDid) {
  ASSERT_EQ("one/two/", shown("<div><p>one</p><hr/>two</div>"));
  ASSERT_EQ(1u, blocks.size());
  EXPECT_LT(blocks[0].y, lines[1].y);
  EXPECT_EQ("a|b/two/", shown("<div><table><tr><td>a</td><td>b</td></tr></table>two</div>"));
}

}  // namespace
