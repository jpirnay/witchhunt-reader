// A range of a Markdown file as HTML (MdHtmlWriter). Every conversion runs with the bytes in chunks of 1, 7 and 4096.
#include <gtest/gtest.h>

#include "MdHtmlTestUtil.h"
#include "MdHtmlWriter.h"

using md_test::bodyOf;
using md_test::write;

namespace {

std::string html(const std::string& text, const TextSpine& range = {}) {
  const std::string whole = write(text, range, 4096);
  for (const size_t chunk : {1, 7}) EXPECT_EQ(write(text, range, chunk), whole) << "chunks of " << chunk;
  return bodyOf(whole);
}

// --- paragraphs -----------------------------------------------------------------------------------------------------

TEST(MdHtmlWriter, LinesOfAParagraphAreJoined) {
  EXPECT_EQ(html("a\nb\n\nc\n"), "<p>a\nb</p>\n<p>c</p>\n");
  EXPECT_EQ(html("  a  b\n   c"), "<p>a  b\nc</p>\n");
  EXPECT_EQ(html(""), "");
  EXPECT_EQ(html("\n \n"), "");
}

TEST(MdHtmlWriter, TwoSpacesOrABackslashBreakALine) {
  EXPECT_EQ(html("a  \nb\\\nc"), "<p>a<br/>\nb<br/>\nc</p>\n");
  EXPECT_EQ(html("a  \n\nb\\\n"), "<p>a</p>\n<p>b\\</p>\n") << "at the end of a paragraph there is nothing to break";
}

TEST(MdHtmlWriter, MarksReachAcrossTheLinesOfAParagraph) {
  EXPECT_EQ(html("a **b\nc** [d\ne](f)"), "<p>a <b>b\nc</b> d\ne</p>\n");
  EXPECT_EQ(html("a **b\n\nc** d"), "<p>a **b</p>\n<p>c** d</p>\n");
}

TEST(MdHtmlWriter, MarkupIsText) { EXPECT_EQ(html("a < b &amp; <p>"), "<p>a &lt; b &amp;amp; &lt;p&gt;</p>\n"); }

// Code of the old kind, which is not read as code: run together it could not be followed.
TEST(MdHtmlWriter, LinesSetInByFourStayLines) {
  EXPECT_EQ(html("a:\n\n    make\n    # a comment\n    make test\n\nb"),
            "<p>a:</p>\n<p>make<br/>\n# a comment<br/>\nmake test</p>\n<p>b</p>\n");
  EXPECT_EQ(html("a\n    b"), "<p>a\nb</p>\n") << "in a paragraph it is one of its lines";
}

TEST(MdHtmlWriter, AnIdeographicIndentBeginsAParagraph) {
  EXPECT_EQ(html("　　雨下\n了。\n　　他走了。\n"), "<p>　　雨下\n了。</p>\n<p>　　他走了。</p>\n");
}

TEST(MdHtmlWriter, AParagraphLongerThanTheBuffer) {
  std::string text;
  for (int i = 0; i < 1000; ++i) text += "word" + std::to_string(i) + (i % 10 == 9 ? "\n" : " ");
  text.pop_back();
  EXPECT_EQ(html(text), "<p>" + text + "</p>\n");
}

TEST(MdHtmlWriter, ALineLongerThanTheBuffer) {
  std::string text;
  for (int i = 0; i < 1000; ++i) text += "word" + std::to_string(i) + " ";
  text += "end";
  EXPECT_EQ(html(text), "<p>" + text + "</p>\n");
  EXPECT_EQ(html("# " + text), "<h1 id=\"h0\">" + text + "</h1>\n");
  EXPECT_EQ(html("- " + text), "<ul>\n<li>" + text + "</li>\n</ul>\n");
}

// --- headings and rules ---------------------------------------------------------------------------------------------

TEST(MdHtmlWriter, AHeadingIsNamedByItsPlaceInTheFile) {
  EXPECT_EQ(html("# A *b*\ntext\n## C\n"), "<h1 id=\"h0\">A <i>b</i></h1>\n<p>text</p>\n<h2 id=\"h13\">C</h2>\n");
  EXPECT_EQ(html("\n### A", {.begin = 100}), "<h3 id=\"h101\">A</h3>\n");
}

TEST(MdHtmlWriter, AHeadingOutsideTheTocHasNoName) {
  EXPECT_EQ(html("> # a"), "<blockquote>\n<h1>a</h1>\n</blockquote>\n");
  EXPECT_EQ(html("- # a"), "<ul>\n<li><h1>a</h1>\n</li>\n</ul>\n");
  EXPECT_EQ(html("1.  a\n\n    # b"), "<ol>\n<li>a<h1>b</h1>\n</li>\n</ol>\n");
}

TEST(MdHtmlWriter, Rule) { EXPECT_EQ(html("a\n\n---\nb"), "<p>a</p>\n<hr/>\n<p>b</p>\n"); }

// --- lists ----------------------------------------------------------------------------------------------------------

TEST(MdHtmlWriter, Bullets) {
  EXPECT_EQ(html("- a\n- b\n\n- c\n\nd"), "<ul>\n<li>a</li>\n<li>b</li>\n<li>c</li>\n</ul>\n<p>d</p>\n");
}

TEST(MdHtmlWriter, NumbersAreTheLayouts) {
  EXPECT_EQ(html("1. a\n1. b"), "<ol>\n<li>a</li>\n<li>b</li>\n</ol>\n");
  EXPECT_EQ(html("7. a\n8. b"), "<ol start=\"7\">\n<li>a</li>\n<li>b</li>\n</ol>\n");
  EXPECT_EQ(html(" 9. a\n10. b"), "<ol start=\"9\">\n<li>a</li>\n<li>b</li>\n</ol>\n") << "set flush right";
}

TEST(MdHtmlWriter, AnItemUnderAnItem) {
  const std::string nested = "<ul>\n<li>a<ul>\n<li>b</li>\n</ul>\n</li>\n<li>c</li>\n</ul>\n";
  EXPECT_EQ(html("- a\n  - b\n- c"), nested);
  EXPECT_EQ(html("- a\n    - b\n- c"), nested);
  EXPECT_EQ(html("- a\n\t- b\n- c"), nested);
  EXPECT_EQ(html("1. a\n  - b\n  - c\n2. d"),
            "<ol>\n<li>a<ul>\n<li>b</li>\n<li>c</li>\n</ul>\n</li>\n<li>d</li>\n</ol>\n");
}

TEST(MdHtmlWriter, BackByTwoLevels) {
  EXPECT_EQ(html("- a\n  - b\n    - c\n- d"),
            "<ul>\n<li>a<ul>\n<li>b<ul>\n<li>c</li>\n</ul>\n</li>\n</ul>\n</li>\n<li>d</li>\n</ul>\n");
}

TEST(MdHtmlWriter, AnotherKindOfListIsAnotherList) {
  EXPECT_EQ(html("- a\n1. b"), "<ul>\n<li>a</li>\n</ul>\n<ol>\n<li>b</li>\n</ol>\n");
}

TEST(MdHtmlWriter, TheTextOfAnItemGoesOn) {
  EXPECT_EQ(html("- a\n  b\nc"), "<ul>\n<li>a\nb\nc</li>\n</ul>\n");
  EXPECT_EQ(html("- a\n\n  b\n\nc"), "<ul>\n<li>a<p>b</p>\n</li>\n</ul>\n<p>c</p>\n");
}

TEST(MdHtmlWriter, Tasks) {
  EXPECT_EQ(html("- [ ] a\n- [x] b\n- c"),
            "<ul style=\"list-style:none\">\n<li>☐ a</li>\n<li>☑ b</li>\n</ul>\n<ul>\n<li>c</li>\n</ul>\n");
  EXPECT_EQ(html("1. [X] a"), "<ol>\n<li>☑ a</li>\n</ol>\n");
  EXPECT_EQ(html("- [y] a"), "<ul>\n<li>[y] a</li>\n</ul>\n");
}

// A line of wrapped prose may begin with a number.
TEST(MdHtmlWriter, ANumberDoesNotBreakAParagraph) {
  EXPECT_EQ(html("on May\n25. We went"), "<p>on May\n25. We went</p>\n");
  EXPECT_EQ(html("so:\n1. a"), "<p>so:</p>\n<ol>\n<li>a</li>\n</ol>\n");
  EXPECT_EQ(html("1. the gate (section\n   4) decides\n2. b"),
            "<ol>\n<li>the gate (section\n4) decides</li>\n<li>b</li>\n</ol>\n");
}

TEST(MdHtmlWriter, AnEmptyItem) {
  EXPECT_EQ(html("-\n- a"), "<ul>\n<li></li>\n<li>a</li>\n</ul>\n");
  EXPECT_EQ(html("- a\n-\n- b"), "<ul>\n<li>a</li>\n<li></li>\n<li>b</li>\n</ul>\n");
  EXPECT_EQ(html("a\n-"), "<p>a\n-</p>\n");
}

TEST(MdHtmlWriter, DeeperThanTheStack) {
  std::string text;
  for (int i = 0; i < 20; ++i) text += std::string(2 * i, ' ') + "- " + std::to_string(i) + "\n";
  const std::string got = html(text);
  for (int i = 0; i < 20; ++i) EXPECT_NE(got.find("<li>" + std::to_string(i)), std::string::npos) << i;
}

// --- quotes ---------------------------------------------------------------------------------------------------------

TEST(MdHtmlWriter, Quotes) {
  EXPECT_EQ(html("> a\n> b\nc\n\nd"), "<blockquote>\n<p>a\nb\nc</p>\n</blockquote>\n<p>d</p>\n");
  EXPECT_EQ(html("> a\n>\n> b"), "<blockquote>\n<p>a</p>\n<p>b</p>\n</blockquote>\n");
  EXPECT_EQ(html("> a\n>> b\n\nc"),
            "<blockquote>\n<p>a</p>\n<blockquote>\n<p>b</p>\n</blockquote>\n</blockquote>\n<p>c</p>\n");
}

TEST(MdHtmlWriter, QuotesInQuotes) {
  std::string open, close;
  for (int i = 0; i < 6; ++i) {
    open += "<blockquote>\n";
    close += "</blockquote>\n";
  }
  EXPECT_EQ(html("> > > > > > a\n>>>>>> b"), open + "<p>a\nb</p>\n" + close);
}

TEST(MdHtmlWriter, AListInAQuoteAndAQuoteInAList) {
  EXPECT_EQ(html("> - a\n> - b"), "<blockquote>\n<ul>\n<li>a</li>\n<li>b</li>\n</ul>\n</blockquote>\n");
  EXPECT_EQ(html("- a\n  > b\n- c"), "<ul>\n<li>a<blockquote>\n<p>b</p>\n</blockquote>\n</li>\n<li>c</li>\n</ul>\n");
}

// --- code -----------------------------------------------------------------------------------------------------------

TEST(MdHtmlWriter, CodeIsAsItIs) {
  EXPECT_EQ(html("a\n```bash\n# *x*\n\n  y <z>\n```\nb"), "<p>a</p>\n<pre># *x*\n\n  y &lt;z&gt;</pre>\n<p>b</p>\n");
  EXPECT_EQ(html("~~~\n```\n~~~"), "<pre>```</pre>\n");
  EXPECT_EQ(html("```\n```"), "");
}

TEST(MdHtmlWriter, TabsInCodeGoToStopsOfFour) {
  EXPECT_EQ(html("```\n\tfoo\tbar\nab\tc\nä\tx\n```"), "<pre>    foo bar\nab  c\nä   x</pre>\n");
}

TEST(MdHtmlWriter, CodeInAListLosesTheListsIndent) {
  EXPECT_EQ(html("1. a\n   ```\n   b\n     c\n d\n   ```\n2. e"),
            "<ol>\n<li>a<pre>b\n  c\nd</pre>\n</li>\n<li>e</li>\n</ol>\n");
}

// Whatever the number: the scan takes what is behind it for code.
TEST(MdHtmlWriter, CodeInAnItemRightAfterAParagraph) {
  EXPECT_EQ(html("a\n5. ```\n   # b\n   ```\n# c"),
            "<p>a</p>\n<ol start=\"5\">\n<li><pre># b</pre>\n</li>\n</ol>\n<h1 id=\"h23\">c</h1>\n");
}

TEST(MdHtmlWriter, CodeInAQuoteEndsWithIt) {
  EXPECT_EQ(html("> ```\n> a\n> > b\nc"), "<blockquote>\n<pre>a\n&gt; b</pre>\n</blockquote>\n<p>c</p>\n");
}

TEST(MdHtmlWriter, ARangeThatStartsInCode) {
  const uint16_t state = [] {
    int quotes = 0;
    const MdLine line = MdLine::classify("~~~~").innermost(&quotes);
    return MdFence(line, quotes).state();
  }();
  EXPECT_EQ(html("# a\n~~~\n~~~~\n# b", {.begin = 5, .state = state}), "<pre># a\n~~~</pre>\n<h1 id=\"h18\">b</h1>\n");
}

TEST(MdHtmlWriter, CodeThatNothingEnds) { EXPECT_EQ(html("```\na\n\n"), "<pre>a\n</pre>\n"); }

TEST(MdHtmlWriter, ALineOfCodeLongerThanTheBuffer) {
  const std::string line = "  " + std::string(3000, 'a') + "  " + std::string(3000, 'b');
  EXPECT_EQ(html("```\n" + line + "\nc\n```"), "<pre>" + line + "\nc</pre>\n");
}

// --- tables ---------------------------------------------------------------------------------------------------------

TEST(MdHtmlWriter, ATableWithItsHeader) {
  EXPECT_EQ(html("| a | **b** |\n|---|:-:|\n| `c` | |\nd"),
            "<table>\n<tr><th><b>a</b></th><th align=\"center\"><b><b>b</b></b></th></tr>\n"
            "<tr><td><code>c</code></td><td align=\"center\"></td></tr>\n</table>\n"
            "<p>d</p>\n");
}

TEST(MdHtmlWriter, ATableWithoutAHeader) {
  EXPECT_EQ(html("| a | b\n| c | d"),
            "<table>\n<tr><td>a</td><td>b</td></tr>\n<tr><td>c</td><td>d</td></tr>\n</table>\n");
  EXPECT_EQ(html("|---|\n| a |"), "<table>\n<tr><td>a</td></tr>\n</table>\n") << "as a range that starts there";
  EXPECT_EQ(html("| a |"), "<table>\n<tr><td>a</td></tr>\n</table>\n");
}

// Common in READMEs. Read as text its lines would run together.
TEST(MdHtmlWriter, ATableWithoutPipesAtItsSides) {
  const std::string table =
      "<table>\n<tr><th><b>a</b></th><th><b>b</b></th></tr>\n<tr><td>c</td><td>d</td></tr>\n<tr><td></td><td>e</td></"
      "tr>\n</table>\n";
  EXPECT_EQ(html("a | b\n--- | :-:\nc | d\n| e"),
            "<table>\n<tr><th><b>a</b></th><th align=\"center\"><b>b</b></th></tr>\n"
            "<tr><td>c</td><td align=\"center\">d</td></tr>\n"
            "<tr><td>e</td></tr>\n</table>\n");
  EXPECT_EQ(html("| a | b |\n---|---\nc | d\n | | e"), table) << "with them in some lines only";
  EXPECT_EQ(html("one\ntwo\na | b\n---|---\nc | d\n||e\n\nf"), "<p>one\ntwo</p>\n" + table + "<p>f</p>\n");
  EXPECT_EQ(html("- a | b\n  ---|---"),
            "<ul>\n<li><table>\n<tr><th><b>a</b></th><th><b>b</b></th></tr>\n</table>\n</li>\n</ul>\n");
}

// `:--`, `:-:` and `--:` under a column, as GitHub writes them: on the header's cell and every one below it.
TEST(MdHtmlWriter, ATablesColumnsAreAligned) {
  EXPECT_EQ(html("| a | b | c | d |\n| :-- | :-: | --: | --- |\n| e | f | g | h |"),
            "<table>\n<tr><th align=\"left\"><b>a</b></th><th align=\"center\"><b>b</b></th>"
            "<th align=\"right\"><b>c</b></th><th><b>d</b></th></tr>\n"
            "<tr><td align=\"left\">e</td><td align=\"center\">f</td><td align=\"right\">g</td><td>h</td></tr>\n"
            "</table>\n");
  EXPECT_EQ(html("a | b\n:-:|--:\n | c\n|d"),
            "<table>\n<tr><th align=\"center\"><b>a</b></th><th align=\"right\"><b>b</b></th></tr>\n"
            "<tr><td align=\"center\">c</td></tr>\n<tr><td align=\"center\">d</td></tr>\n</table>\n")
      << "without pipes at its sides, and under a paragraph's last line";
  EXPECT_EQ(html("| --: |\n| a |"), "<table>\n<tr><td align=\"right\">a</td></tr>\n</table>\n") << "no header";
}

TEST(MdHtmlWriter, AnAlignmentIsItsTablesAlone) {
  EXPECT_EQ(html("| a |\n| --: |\n| b |\n\n| c |\n| --- |\n\n| d |\n| e |"),
            "<table>\n<tr><th align=\"right\"><b>a</b></th></tr>\n<tr><td align=\"right\">b</td></tr>\n</table>\n"
            "<table>\n<tr><th><b>c</b></th></tr>\n</table>\n"
            "<table>\n<tr><td>d</td></tr>\n<tr><td>e</td></tr>\n</table>\n");
}

// A layout with more columns is no grid, and aligns none.
TEST(MdHtmlWriter, ColumnsPastTheEighthHaveNone) {
  std::string header, marks, cells;
  for (int i = 0; i < 9; ++i) {
    header += "|a";
    marks += "|--:";
    cells += i < 8 ? "<th align=\"right\"><b>a</b></th>" : "<th><b>a</b></th>";
  }
  EXPECT_EQ(html(header + "|\n" + marks + "|"), "<table>\n<tr>" + cells + "</tr>\n</table>\n");
}

TEST(MdHtmlWriter, WhatIsNoTable) {
  EXPECT_EQ(html("a | b\nc | d"), "<p>a | b\nc | d</p>\n");
  EXPECT_EQ(html("a\n---|---"), "<p>a\n---|---</p>\n");
  const std::string wide(3000, 'a');
  EXPECT_EQ(html(wide + " | b\n---|---"), "<p>" + wide + " | b\n---|---</p>\n") << "its start is gone from the buffer";
}

TEST(MdHtmlWriter, AnEscapedPipeStaysInItsCell) {
  EXPECT_EQ(html("| a \\| b | `c \\| d` |"), "<table>\n<tr><td>a | b</td><td><code>c | d</code></td></tr>\n</table>\n");
}

TEST(MdHtmlWriter, ARowLongerThanTheBuffer) {
  std::string cell;
  for (int i = 0; i < 700; ++i) cell += "word ";
  cell.pop_back();
  EXPECT_EQ(html("| " + cell + " | b |\n| c | d |"),
            "<table>\n<tr><td>" + cell + "</td><td>b</td></tr>\n<tr><td>c</td><td>d</td></tr>\n</table>\n");
}

// --- counting -------------------------------------------------------------------------------------------------------

// Editors pad a table's columns to their widest cell, and its marks with them.
TEST(MdHtmlWriter, MarksUnderAHeaderLongerThanTheBuffer) {
  const std::string body = "<tr><td>c</td><td>d</td></tr>\n</table>\n<p>After.</p>\n";
  const std::string header = "<table>\n<tr><th><b>a</b></th><th><b>b</b></th></tr>\n";
  for (const size_t each : {500, 1100, 2100, 5000}) {
    const std::string marks = std::string(each, '-');
    EXPECT_EQ(html("| a | b |\n| " + marks + " | " + marks + " |\n| c | d |\n\nAfter."), header + body) << each;
    EXPECT_EQ(html("a | b\n" + marks + " | " + marks + "\nc | d\n\nAfter."), header + body) << each;
    // The header is padded as they are, and its rows.
    const std::string pad(each, ' ');
    EXPECT_EQ(
        html("| a" + pad + "| b" + pad + "|\n|" + marks + "|" + marks + "|\n| c" + pad + "| d" + pad + "|\n\nAfter."),
        header + body)
        << each;
    EXPECT_EQ(html("a" + pad + "| b\n" + marks + "|" + marks + "\nc" + pad + "| d\n\nAfter."), header + body) << each;
  }
}

// The columns behind the first pieces' worth of marks have their alignment too.
TEST(MdHtmlWriter, APaddedTablesColumnsAreAligned) {
  const std::string pad(1500, ' ');
  const std::string marks(1500, '-');
  EXPECT_EQ(html("| a" + pad + "| b" + pad + "| c" + pad + "|\n| :" + marks + " | :" + marks + ": | " + marks +
                 ": |\n| d | e | f |"),
            "<table>\n<tr><th align=\"left\"><b>a</b></th><th align=\"center\"><b>b</b></th>"
            "<th align=\"right\"><b>c</b></th></tr>\n"
            "<tr><td align=\"left\">d</td><td align=\"center\">e</td><td align=\"right\">f</td></tr>\n</table>\n");
}

// Not padding: a table drawn in a block of code.
TEST(MdHtmlWriter, SpacesInCodeStay) {
  const std::string line = "| a" + std::string(3000, ' ') + "| b |";
  EXPECT_EQ(html("```\n" + line + "\n```"), "<pre>" + line + "</pre>\n");
  EXPECT_EQ(html("> ```\n> " + line + "\n> ```"), "<blockquote>\n<pre>" + line + "</pre>\n</blockquote>\n");
}

TEST(MdHtmlWriter, ARuleLongerThanTheBuffer) {
  EXPECT_EQ(html("a\n\n" + std::string(5000, '-') + "\nb"), "<p>a</p>\n<hr/>\n<p>b</p>\n");
}

TEST(MdHtmlWriter, FencesLongerThanTheBuffer) {
  const std::string fence(5000, '`');
  EXPECT_EQ(html(fence + "\ncode\n" + fence + "\ntext"), "<pre>code</pre>\n<p>text</p>\n");
  EXPECT_EQ(html("~~~ " + std::string(5000, 'x') + "\ncode\n~~~\ntext"), "<pre>code</pre>\n<p>text</p>\n");
}

// The first piece of the line is nothing but marks; the text comes in a later one.
TEST(MdHtmlWriter, TextBehindMarksLongerThanTheBufferStays) {
  std::string spaced;
  for (int i = 0; i < 1500; ++i) spaced += "- ";
  EXPECT_EQ(html(spaced + "Chapter *one*\nb"), "<hr/>\n<p>Chapter <i>one</i>\nb</p>\n");
  EXPECT_EQ(html(std::string(5000, '*') + " *Chapter* one"), "<hr/>\n<p><i>Chapter</i> one</p>\n");
  const std::string fence(5000, '`');
  EXPECT_EQ(html(fence + "\ncode\n" + fence + " text"), "<pre>code</pre>\n<p>text</p>\n");
  const std::string row = html("| a |\n|" + spaced + "| b | c |\n| d |");
  EXPECT_EQ(row, "<table>\n<tr><th><b>a</b></th></tr>\n<tr><td>b</td><td>c</td></tr>\n<tr><td>d</td></tr>\n</table>\n");
}

// Data of a web service, say, pasted as ```{...}``` without a line end. Taken for the start of a block, its text went,
// and what followed it was code up to the next fence.
TEST(MdHtmlWriter, CodeInOneLineLongerThanTheBufferIsNoFence) {
  for (const char* before : {"", "a\n\n", "> ", "- "}) {
    for (const std::string& code : {std::string(5000, 'x'), "{ " + std::string(5000, 'x'),
                                    "js " + std::string(1500, 'x') + " " + std::string(1500, 'y')}) {
      const std::string text = before + ("```" + code + "```\n\n# b\n");
      const std::string got = html(text);
      EXPECT_EQ(got.find("<pre>"), std::string::npos) << before;
      EXPECT_NE(got.find("<h1 id="), std::string::npos) << before << ": what follows is no code";
      EXPECT_EQ(std::count(got.begin(), got.end(), 'x'), std::count(code.begin(), code.end(), 'x')) << before;
    }
  }
  const std::string code = "```" + std::string(3000, 'x') + "```";
  EXPECT_EQ(html("a\n" + code + "\nb"), "<p>a\n" + code + "\nb</p>\n") << "a line of its paragraph";
}

TEST(MdHtmlWriter, CountsWhatALayoutCounts) {
  for (const char* text : {"a *b*\nc  \nd", "- [x] a\n- b\n\n> c", "| a | b |\n|---|---|\n| c | d |",
                           "```\na b\n\tc\n```", "# A & B\n<c> ![d](e)", "x\\\n\ny\\"}) {
    md_test::StringPrint out;
    MdHtmlWriter writer({}, out);
    ASSERT_TRUE(writer.feed(reinterpret_cast<const uint8_t*>(text), strlen(text)));
    ASSERT_TRUE(writer.finish());
    EXPECT_EQ(writer.visibleBytes(), md_test::visibleText(out.text).size()) << text;
  }
}

TEST(MdHtmlWriter, AFailedWrite) {
  md_test::StringPrint out;
  out.room = 5000;
  MdHtmlWriter writer({}, out);
  const std::string text(20000, 'a');
  writer.feed(reinterpret_cast<const uint8_t*>(text.data()), text.size());
  EXPECT_FALSE(writer.finish());
  EXPECT_FALSE(out.text.ends_with(kTextHtmlEnd));
}

}  // namespace
