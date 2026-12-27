// The space around what is no text: a table, a rule, a picture, a frame. It is as tall as between two paragraphs, and
// where the book sets it. The space below was lost, the paragraph's above came twice, and the margins of a table's
// cells were added up below it.
#include <gtest/gtest.h>

#include <string>

#include "PlacedChapter.h"

namespace {

constexpr int kLine = 24;  // a line of the host font
constexpr int kHalfLine = kLine / 2;

const std::string kTable = "<table><tr><td>one</td><td>two</td></tr></table>";
const std::string kPicture = "<img src=\"tall.png\" alt=\"P\"/>";
const std::string kRule = "<hr/>";

std::string styled(const std::string& element, const std::string& style, const std::string& what) {
  return "<" + element + " style=\"" + style + "\">" + what + "</" + element + ">";
}
std::string p(const std::string& what, const std::string& margin) {
  return styled("p", "text-indent:0;margin:" + margin, what);
}

struct SpaceAround : PlacedChapter {
  const Placed& line(const std::string& words) const {
    for (const Placed& it : lines) {
      if (it.name == words) return it;
    }
    ADD_FAILURE() << "no line " << words;
    static const Placed none;
    return none;
  }
  // The table, the rule or the picture of the last shown(), or its frame.
  const Placed& thing() const {
    static const Placed none;
    for (const auto* placed : {&blocks, &pictures, &frames}) {
      if (!placed->empty()) return placed->front();
    }
    ADD_FAILURE() << "nothing but text";
    return none;
  }
  // The space between the lines "A" and "B" and what stands between them.
  int above() const { return thing().y - (line("A").y + kLine); }
  int below() const { return line("B").y - (thing().y + thing().height); }
};

TEST_F(SpaceAround, ItIsAsTallAsBetweenParagraphs) {
  shown(p("A", "20px 0") + p("B", "20px 0"));
  ASSERT_EQ(20, line("A").y);
  ASSERT_EQ(20 + kLine + 20, line("B").y);
  for (const std::string& what : {kTable, kPicture, kRule}) {
    SCOPED_TRACE(what);
    shown(p("A", "20px 0") + what + p("B", "20px 0"));
    EXPECT_EQ(20, line("A").y);
    EXPECT_EQ(20, above());
    EXPECT_EQ(20, below());
    shown(p("A", "20px 0 30px") + what + p("B", "40px 0"));
    EXPECT_EQ(30, above());
    EXPECT_EQ(40, below());
  }
}

// Its margins collapse with the paragraphs', as theirs do with one another; what pads it adds to them.
TEST_F(SpaceAround, AnElementAroundItAddsItsOwn) {
  for (const std::string& what : {kTable, kPicture, kRule}) {
    SCOPED_TRACE(what);
    shown(p("A", "20px 0") + styled("div", "margin:30px 0", what) + p("B", "20px 0"));
    EXPECT_EQ(30, above());
    EXPECT_EQ(30, below());
    shown(p("A", "20px 0") + styled("div", "padding:30px 0", what) + p("B", "20px 0"));
    EXPECT_EQ(50, above());
    EXPECT_EQ(50, below());
  }
}

TEST_F(SpaceAround, ATableAndARuleHaveMarginsOfTheirOwn) {
  for (const std::string margin : {"30px", "5px"}) {
    const int expected = margin == "30px" ? 30 : 20;
    for (const std::string& what : {"<table style=\"margin:" + margin + " 0\"><tr><td>one</td></tr></table>",
                                    "<hr style=\"margin:" + margin + " 0\"/>"}) {
      SCOPED_TRACE(what);
      shown(p("A", "20px 0") + what + p("B", "20px 0"));
      EXPECT_EQ(expected, above());
      EXPECT_EQ(expected, below());
    }
  }
}

// A rule the book sets no margin for keeps half a line to the text, also in an element of its own and whatever the
// reader's space between paragraphs.
TEST_F(SpaceAround, ARuleKeepsHalfALine) {
  for (const bool spacing : {false, true}) {
    profile.extraParagraphSpacing = spacing;
    for (const std::string& what : {kRule, "<div>" + kRule + "</div>"}) {
      SCOPED_TRACE(what);
      shown(p("A", "0") + what + p("B", "0"));
      EXPECT_EQ(kHalfLine + (spacing ? kHalfLine : 0), above());
      EXPECT_EQ(kHalfLine, below());
    }
  }
}

// The reader's extra paragraph spacing is below a table and a picture too, as it is between two paragraphs: besides
// what the book sets there.
TEST_F(SpaceAround, TheReadersSpacingIsBelowItToo) {
  profile.extraParagraphSpacing = true;
  shown(p("A", "0") + p("B", "0"));
  ASSERT_EQ(line("A").y + kLine + kHalfLine, line("B").y);
  for (const std::string& what : {kTable, kPicture, "<div>" + kPicture + "</div>", "<p>" + kPicture + "</p>",
                                  std::string("<p><img src=\"a.png\" alt=\"P\"/></p>")}) {
    SCOPED_TRACE(what);
    shown(p("A", "0") + what + p("B", "0"));
    EXPECT_EQ(kHalfLine, above());
    EXPECT_EQ(kHalfLine, below());
    shown(p("A", "20px 0") + what + p("B", "20px 0"));
    EXPECT_EQ(20 + kHalfLine, above());
    EXPECT_EQ(20 + kHalfLine, below());
  }
  // The text of its own paragraph, on the next line or after a <br>.
  for (const std::string between : {"", "<br/>"}) {
    SCOPED_TRACE(between);
    shown(p("A " + kPicture + between + "B", "0"));
    EXPECT_EQ(kHalfLine, above());
    EXPECT_EQ(kHalfLine, below());
  }
  // Rows set as paragraphs have theirs once.
  shown(p("A", "0") + "<table><tr><td rowspan=\"2\">first</td><td>x</td></tr><tr><td>last</td></tr></table>" +
        p("B", "0"));
  EXPECT_TRUE(blocks.empty());
  EXPECT_EQ(line("last").y + kLine + kHalfLine, line("B").y);
  // A table with nothing in it adds none.
  shown(p("A", "0") + "<table></table>" + p("B", "0"));
  EXPECT_EQ(line("A").y + kLine + kHalfLine, line("B").y);
}

// One picture may be cut into strips.
TEST_F(SpaceAround, PicturesInARowStayTogether) {
  profile.extraParagraphSpacing = true;
  const auto strip = [](const std::string& file) { return "<img src=\"" + file + "\" alt=\"P\"/>"; };
  for (const std::string file : {"tall.png", "a.png"}) {
    const std::string one = strip(file);
    for (const std::string& strips : {p(one + one, "0"), p(one, "0") + p(one, "0"),
                                      "<div>" + one + "</div><div>" + one + "</div>", p(one + "<br/>" + one, "0")}) {
      SCOPED_TRACE(strips);
      shown(p("A", "0") + strips + p("B", "0"));
      ASSERT_EQ(2u, pictures.size());
      if (pictures[1].x == pictures[0].x) {
        EXPECT_EQ(pictures[0].y + pictures[0].height, pictures[1].y);
      }
      EXPECT_EQ(pictures[1].y + pictures[1].height + kHalfLine, line("B").y);
    }
  }
}

// A frame ends with what stands in it; the reader's spacing is under the frame.
TEST_F(SpaceAround, TheReadersSpacingIsNotInTheFrame) {
  const auto height = [this](const std::string& what, const bool spacing) {
    profile.extraParagraphSpacing = spacing;
    shown(p("A", "0") + styled("div", "border:1px solid", what) + p("B", "0"));
    EXPECT_EQ(1u, frames.size());
    if (frames.empty()) return 0;
    EXPECT_EQ(frames[0].y + frames[0].height + (spacing ? kHalfLine : 0), line("B").y);
    return frames[0].height;
  };
  for (const std::string& what : {kTable, kPicture}) {
    SCOPED_TRACE(what);
    EXPECT_EQ(height(what, false), height(what, true));
  }
}

TEST_F(SpaceAround, BlankLinesStayAboveIt) {
  for (const std::string& what : {kTable, kPicture, kRule}) {
    SCOPED_TRACE(what);
    shown(p("A", "20px 0") + "<br/>" + what + p("B", "20px 0"));
    EXPECT_GE(above(), 20 + kLine);
    EXPECT_EQ(20, below());
  }
}

TEST_F(SpaceAround, TheSpaceInATablesCellsIsNotBelowTheTable) {
  const std::string cell = "<td><p style=\"margin:15px 0;padding:5px 0\">cell</p></td>";
  const std::string row = "<tr>" + cell + cell + "</tr>";
  shown(p("A", "20px 0") + "<table>" + row + row + row + "</table>" + p("B", "20px 0"));
  EXPECT_EQ(20, above());
  EXPECT_EQ(20, below());
  // Nor where the rows are set as paragraphs.
  shown(p("A", "20px 0") + "<table><tr><td rowspan=\"2\">first</td>" + cell + "</tr>" + row + "</table>" +
        p("B", "20px 0"));
  ASSERT_GE(lines.size(), 3u);
  EXPECT_EQ(lines[lines.size() - 2].y + kLine + 20, line("B").y);
}

// The first paragraph's margin was under the last one too, inside the frame.
TEST_F(SpaceAround, AFrameHoldsItsParagraphsSpaceOnce) {
  const auto framed = [this](const std::string& margin) {
    shown(p("A", "0") + styled("div", "border:1px solid", p("in", margin)) + p("B", "0"));
  };
  framed("0");
  ASSERT_EQ(1u, frames.size());
  const int plainHeight = frames[0].height;
  const int plainTop = line("in").y - frames[0].y;
  framed("40px 0 0");
  ASSERT_EQ(1u, frames.size());
  EXPECT_EQ(plainHeight + 40, frames[0].height);
  EXPECT_EQ(plainTop + 40, line("in").y - frames[0].y);
  EXPECT_EQ(frames[0].y + frames[0].height, line("B").y);
}

// A paragraph's space is around it, not around the picture in it.
TEST_F(SpaceAround, AParagraphsPictureHasNoSpaceOfTheParagraphs) {
  shown(p("A " + kPicture + " B", "20px 0") + p("C", "0"));
  EXPECT_EQ(20, line("A").y);
  EXPECT_EQ(0, above());
  EXPECT_EQ(0, below());
  EXPECT_EQ(line("B").y + kLine + 20, line("C").y);
  shown(p("<img src=\"a.png\" alt=\"1\"/> <img src=\"b.png\" alt=\"2\"/>", "20px 0") + p("B", "0"));
  ASSERT_EQ(2u, pictures.size());
  EXPECT_EQ(20, pictures[0].y);
  EXPECT_EQ(pictures[0].y + pictures[0].height, pictures[1].y);
  EXPECT_EQ(pictures[1].y + pictures[1].height + 20, line("B").y);
}

TEST_F(SpaceAround, APictureHasMarginsOfItsOwn) {
  const auto picture = [](const std::string& file, const std::string& margin) {
    return "<img src=\"" + file + "\" alt=\"P\" style=\"margin:" + margin + "\"/>";
  };
  for (const std::string file : {"tall.png", "a.png"}) {
    SCOPED_TRACE(file);
    shown(p("A", "20px 0") + "<div>" + picture(file, "30px 0 40px") + "</div>" + p("B", "20px 0"));
    EXPECT_EQ(30, above());
    EXPECT_EQ(40, below());
    shown(p("A", "20px 0") + p(picture(file, "5px 0"), "25px 0") + p("B", "20px 0"));
    EXPECT_EQ(25, above());
    EXPECT_EQ(25, below());
  }
  // It gives way as any space does.
  shown("<div style=\"margin:0\"><img src=\"tall.png\" alt=\"P\" style=\"margin:500px 0\"/></div>");
  expectOnThePages();
  EXPECT_EQ(1, pages);
}

// A picture that floats beside no text is below the space above it too.
TEST_F(SpaceAround, AFloatStandsBelowTheSpace) {
  shown(p("A", "0") +
        styled("div", "margin-top:30px", styled("div", "float:left", "<img src=\"a.png\" alt=\"1\"/>") + kTable) +
        p("B", "0"));
  ASSERT_EQ(1u, pictures.size());
  ASSERT_EQ(1u, blocks.size());
  EXPECT_EQ(line("A").y + kLine + 30, pictures[0].y);
  EXPECT_EQ(pictures[0].y + pictures[0].height, blocks[0].y);
}

// As above a paragraph: lost at a page's end, kept after a break of the book's own.
TEST_F(SpaceAround, APageEndTakesIt) {
  std::string page;
  for (int i = 0; i < 30; ++i) page += p("line", "0");
  for (const std::string& what : {kTable, kPicture, kRule}) {
    SCOPED_TRACE(what);
    shown(page + styled("div", "margin-top:50px", what) + p("B", "0"));
    EXPECT_EQ(2, pages);
    EXPECT_EQ(1, thing().page);
    EXPECT_EQ(0, thing().y);
    shown(p("A", "0") + styled("div", "page-break-before:always;margin-top:50px", what) + p("B", "0"));
    EXPECT_EQ(2, pages);
    EXPECT_EQ(1, thing().page);
    EXPECT_EQ(50, thing().y);
  }
}

// The y of the page counts to 32767.
TEST_F(SpaceAround, NoSpaceIsTooTall) {
  EXPECT_EQ("A/B/", shown(p("A", "32700px 0") + p("B", "32700px 0")));
  expectOnThePages();
  EXPECT_EQ("one|two/B/", shown(styled("div", "margin:32700px 0", kTable) + p("B", "0")));
  expectOnThePages();
}

}  // namespace
