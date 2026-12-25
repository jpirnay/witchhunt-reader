// The marks inside a line of Markdown (MdInline): what they make of it as HTML, and what is left of it as a title.
#include <gtest/gtest.h>

#include <array>
#include <string>

#include "MdInline.h"

namespace {

std::string html(const std::string& text) {
  class Collect final : public MdInline::Out {
   public:
    void text(const std::string_view bytes) override { all.append(bytes); }
    void tag(const std::string_view tag) override { all.append(tag); }
    std::string all;
  } out;
  MdInline::write(text, out);
  return out.all;
}

std::string plain(const std::string& text) {
  std::array<char, 64> buffer{};
  return {buffer.data(), MdInline::plain(text, buffer.data(), buffer.size())};
}

// --- the cases of the parser this follows (MdParserTest) ------------------------------------------------------------

TEST(MdInline, UnderscoresInAWordStay) {
  EXPECT_EQ(html("foo_bar_baz"), "foo_bar_baz");
  EXPECT_EQ(html("a_b + c_d"), "a_b + c_d");
  EXPECT_EQ(html("a__b__c"), "a__b__c");
}

TEST(MdInline, Emphasis) {
  EXPECT_EQ(html("foo _bar_ baz"), "foo <i>bar</i> baz");
  EXPECT_EQ(html("foo *bar* baz"), "foo <i>bar</i> baz");
  EXPECT_EQ(html("foo __bar__ baz"), "foo <b>bar</b> baz");
  EXPECT_EQ(html("foo **bar** baz"), "foo <b>bar</b> baz");
  EXPECT_EQ(html("foo ~~bar~~ baz"), "foo <del>bar</del> baz");
  EXPECT_EQ(html("***a***"), "<b><i>a</i></b>");
}

TEST(MdInline, Code) {
  EXPECT_EQ(html("run `pio run` now"), "run <code>pio run</code> now");
  EXPECT_EQ(html("a ` b"), "a ` b");
  EXPECT_EQ(html("\\`not code\\`"), "`not code`");
}

TEST(MdInline, AnEscapedTildeStrikesNothing) { EXPECT_EQ(html("foo \\~~bar~~ baz"), "foo ~~bar~~ baz"); }

// --- emphasis -------------------------------------------------------------------------------------------------------

TEST(MdInline, EmphasisInEmphasis) {
  EXPECT_EQ(html("**a *b* c**"), "<b>a <i>b</i> c</b>");
  EXPECT_EQ(html("*a **b** c*"), "<i>a <b>b</b> c</i>");
  EXPECT_EQ(html("*a **b***"), "<i>a <b>b</b></i>");
  EXPECT_EQ(html("**_a_**"), "<b><i>a</i></b>");
  EXPECT_EQ(html("***a** b*"), "<b><i>a</i></b><i> b</i>") << "tags nest whatever the marks do";
}

TEST(MdInline, MarksThatCrossStillGiveTagsThatNest) {
  EXPECT_EQ(html("**a *b** c*"), "<b>a <i>b</i></b><i> c</i>");
  EXPECT_EQ(html("~~a **b~~ c**"), "<del>a <b>b</b></del><b> c</b>");
}

TEST(MdInline, AMarkWithSpaceAroundItIsText) {
  EXPECT_EQ(html("2 * 3 * 4"), "2 * 3 * 4");
  EXPECT_EQ(html("a ** b ** c"), "a ** b ** c");
  EXPECT_EQ(html("a ~~ b ~~ c"), "a ~~ b ~~ c");
}

TEST(MdInline, AMarkWithoutItsSecondIsText) {
  EXPECT_EQ(html("a footnote* here"), "a footnote* here");
  EXPECT_EQ(html("*a note"), "*a note");
  EXPECT_EQ(html("**a note"), "**a note");
  EXPECT_EQ(html("*a **b** c"), "*a <b>b</b> c");
  EXPECT_EQ(html("**a*"), "*<i>a</i>");
  EXPECT_EQ(html("~~a"), "~~a");
}

// "L*" is a unit. After a word and before a full stop a mark opens nothing.
TEST(MdInline, AMarkBetweenAWordAndPunctuationOnlyCloses) {
  EXPECT_EQ(html("3-5 L* off, the levels' L*. From 5.3 to 2.7 L*, mean"),
            "3-5 L* off, the levels' L*. From 5.3 to 2.7 L*, mean");
  EXPECT_EQ(html("**a.** *\"b\"* (*c*)"), "<b>a.</b> <i>\"b\"</i> (<i>c</i>)");
  EXPECT_EQ(html("**中文(x)**中文"), "<b>中文(x)</b>中文");
}

TEST(MdInline, EmphasisInAWord) { EXPECT_EQ(html("un*believ*able"), "un<i>believ</i>able"); }

TEST(MdInline, EmphasisAcrossALineEnd) { EXPECT_EQ(html("*a\nb*"), "<i>a\nb</i>"); }

// --- code -----------------------------------------------------------------------------------------------------------

TEST(MdInline, NothingIsAMarkInCode) {
  EXPECT_EQ(html("`*a* [b](c) \\`"), "<code>*a* [b](c) \\</code>");
  EXPECT_EQ(html("*a `*` b*"), "<i>a <code>*</code> b</i>");
}

TEST(MdInline, CodeWithBackticksInIt) {
  EXPECT_EQ(html("``a`b``"), "<code>a`b</code>");
  EXPECT_EQ(html("`` `a` ``"), "<code>`a`</code>");
  EXPECT_EQ(html("``a`"), "``a`");
}

TEST(MdInline, CodeAcrossALineEnd) { EXPECT_EQ(html("`a\vb`"), "<code>a\nb</code>"); }

// --- links and pictures ---------------------------------------------------------------------------------------------

TEST(MdInline, ALinkIsItsText) {
  EXPECT_EQ(html("see [the *docs*](http://a.b/c_d_e \"T\") now"), "see the <i>docs</i> now");
  EXPECT_EQ(html("[a [b] c](d)"), "a [b] c");
  EXPECT_EQ(html("[a](b_(c)) d"), "a d");
  EXPECT_EQ(html("[a](b) [c](d)"), "a c");
}

TEST(MdInline, CodeGoesBeforeALink) {
  EXPECT_EQ(html("[a `b](c)` d] [e](f)"), "[a <code>b](c)</code> d] e");
  EXPECT_EQ(html("[`a[0]`](b)"), "<code>a[0]</code>");
  EXPECT_EQ(html("[<http://a](b>) [c](d)"), "http://a](b) c") << "nor does an address leave a link open";
}

TEST(MdInline, WhatIsNoLinkStays) {
  EXPECT_EQ(html("[a] (b)"), "[a] (b)");
  EXPECT_EQ(html("[a][b]"), "[a][b]");
  EXPECT_EQ(html("[a](b"), "[a](b");
  EXPECT_EQ(html("[^1]"), "[^1]");
  EXPECT_EQ(html("a[1"), "a[1");
}

TEST(MdInline, APictureIsItsNameInBrackets) {
  EXPECT_EQ(html("a ![b_c_](d.png) e"), "a [b_c_] e");
  EXPECT_EQ(html("[![Build](a.svg)](http://b)"), "[Build]");
  EXPECT_EQ(html("wow![a]"), "wow![a]");
}

TEST(MdInline, AnAddressInAngleBrackets) {
  EXPECT_EQ(html("<https://a.b/_c_>"), "https://a.b/_c_");
  EXPECT_EQ(html("<me@a.b>"), "me@a.b");
  EXPECT_EQ(html("a <br> b"), "a <br> b");
  EXPECT_EQ(html("a < b"), "a < b");
}

// --- escapes and breaks ---------------------------------------------------------------------------------------------

TEST(MdInline, Escapes) {
  EXPECT_EQ(html("\\*a\\* \\_ \\[ \\# \\| \\\\"), "*a* _ [ # | \\");
  EXPECT_EQ(html("C:\\Users\\me"), "C:\\Users\\me") << "only a mark can be escaped";
  EXPECT_EQ(html("a\\"), "a\\");
}

TEST(MdInline, Breaks) {
  EXPECT_EQ(html("a\nb"), "a\nb");
  EXPECT_EQ(html("a\\\nb"), "a<br/>\nb");
  EXPECT_EQ(html("a\vb"), "a<br/>\nb") << "the writer's mark for two spaces at a line's end";
  EXPECT_EQ(html("**a\vb**"), "<b>a<br/>\nb</b>");
}

TEST(MdInline, Plain) {
  EXPECT_EQ(plain("The **bold** `code` [link](x)"), "The bold code link");
  EXPECT_EQ(plain(""), "");
  const std::string wide = "字字字字字字字字字字字字字字字字字字字字字字字字";
  EXPECT_EQ(plain(wide), wide.substr(0, 63)) << "cut between characters";
}

}  // namespace
