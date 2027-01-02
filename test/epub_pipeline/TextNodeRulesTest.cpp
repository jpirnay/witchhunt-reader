// The text() numbering and .M offsets we push and pull follow crengine's DOM, not our SAX stream.
// Rules R1-R8 and the crengine functions they come from are in ChapterXPathForwardMapper.cpp's
// header comment. Offsets below are visible bytes before the target word (Task 1's rule: every
// non-whitespace byte counts; NBSP from &nbsp; is two).
#include <KOReaderSync/ChapterXPathIndexer.h>
#include <KOReaderSync/ProgressMapper.h>
#include <gtest/gtest.h>

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>

#include "SyntheticBook.h"
#include "test/shims/HostTempDir.h"

namespace {
namespace fs = std::filesystem;

struct TextNodeRules : testing::Test {
  fs::path work;
  int bookCount = 0;
  void SetUp() override {
    work = hostTempDir() /
           (std::string("text_node_rules_") + testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override { fs::remove_all(work); }

  std::string push(const std::string& body, const uint32_t offset) {
    return ChapterXPathIndexer::findXPathForVisibleOffset(syntheticBook(work, bookCount++, body), 0, offset);
  }
  // The visible offset the pull lands on for a KOReader text point, or UINT32_MAX when inexact.
  uint32_t pull(const std::string& body, const std::string& xpath) {
    const auto pos = ProgressMapper::toCrossPoint(syntheticBook(work, bookCount++, body),
                                                  KOReaderPosition{xpath, ProgressPpb(ProgressPpb::kWhole / 2)});
    return pos.hasVisibleTextOffset ? pos.visibleTextOffset : UINT32_MAX;
  }
};

const std::string kP = "/body/DocFragment[1]/body/";

// R1: the leading whitespace of a block is not a text node.
TEST_F(TextNodeRules, LeadingWhitespaceOfABlockIsNotANode) {
  EXPECT_EQ(push("<p>\n  <em>x</em> rest of it</p>", 1), kP + "p[1]/text()[1].1");
}

// R2: a whitespace run is one codepoint.
TEST_F(TextNodeRules, HardWrappedParagraphCountsCollapsedCodepoints) {
  EXPECT_EQ(push("<p>Hello\n      world\n      again</p>", 10), kP + "p[1]/text()[1].12");
}

// R2 across SAX chunks: a run longer than any parser buffer is still one codepoint.
TEST_F(TextNodeRules, AWhitespaceRunSplitAcrossChunksIsStillOneCodepoint) {
  const std::string run(3000, ' ');
  EXPECT_EQ(push("<p>Hello" + run + "world</p>", 5), kP + "p[1]/text()[1].6");
  EXPECT_EQ(push("<p>" + run + "<em>x</em> rest</p>", 1), kP + "p[1]/text()[1].1");
}

// R5: pre keeps everything.
TEST_F(TextNodeRules, PreKeepsRawWhitespaceAndItsLeadingRun) {
  EXPECT_EQ(push("<pre>Hello\n      world</pre>", 5), kP + "pre[1]/text()[1].12");
  EXPECT_EQ(push("<pre>\n  <b>x</b> y</pre>", 1), kP + "pre[1]/text()[2].1");
}

// R3: whitespace next to a block sibling is gone in mixed content; between inlines it stays.
TEST_F(TextNodeRules, MixedContentDropsWhitespaceNextToBlocks) {
  EXPECT_EQ(push("<div>\n<p>a</p>\n<span>s</span>\nloose text</div>", 2), kP + "div[1]/text()[1].1");
  EXPECT_EQ(push("<div>\n<span>s</span>\nloose <em>e</em> text\n<p>later</p></div>", 7), kP + "div[1]/text()[2].1");
  // The space between the spans has inline neighbours on both sides: it stays as text()[1].
  EXPECT_EQ(push("<div><p>c</p><span>a</span> <span>b</span>tail</div>", 3), kP + "div[1]/text()[2].0");
}

// A text of whitespace only is a place too, that of the text after it: KOReader names it for a page that begins with a
// picture or a line break.
TEST_F(TextNodeRules, ATextOfWhitespaceIsFoundWhereCrengineKeepsIt) {
  const std::string spaced = "<p>aaaa</p><p><b>b</b> <i>i</i> rest</p>";
  EXPECT_EQ(pull(spaced, kP + "p[2]/text()[1].0"), 5u);
  EXPECT_EQ(pull(spaced, kP + "p[2]/text()[1].1"), 5u);
  EXPECT_EQ(pull(spaced, kP + "p[2]/text()[2].0"), 6u);
  EXPECT_EQ(pull("<p>aaaa</p><h2><a id=\"x\"></a>\n<br/>\n<img src=\"p.png\"/>\ntitle</h2>", kP + "h2[1]/text()[2].0"),
            4u);
  EXPECT_EQ(pull("<p>x<b>y</b> </p><p>z</p>", kP + "p[1]/text()[2].0"), 2u);  // the last child
  EXPECT_EQ(pull("<pre>x<b>y</b>\n\n<b>z</b></pre>", kP + "pre[1]/text()[2].2"), 2u);
  // One that crengine drops (R1, R3) is none.
  EXPECT_EQ(pull("<p>\n<em>x</em></p>", kP + "p[1]/text()[1].0"), UINT32_MAX);
  EXPECT_EQ(pull("<div><p>a</p>\n<p>b</p></div>", kP + "div[1]/text()[1].0"), UINT32_MAX);
}

// R6: a comment, a CDATA section and a processing instruction end a text node, without being an element with a name.
// The nodes are those KOReader's own engine (v2026.07.2-310) has for the same markup.
TEST_F(TextNodeRules, ACommentEndsATextNode) {
  const std::string body = "<p>aaaa <!-- note --> bbbb <em>cccc</em> dddd</p>";
  EXPECT_EQ(push(body, 0), kP + "p[1]/text()[1].0");
  EXPECT_EQ(push(body, 4), kP + "p[1]/text()[2].1");
  EXPECT_EQ(push(body, 12), kP + "p[1]/text()[3].1");
  EXPECT_EQ(pull(body, kP + "p[1]/text()[1].5"), 4u);
  EXPECT_EQ(pull(body, kP + "p[1]/text()[2].3"), 6u);
  EXPECT_EQ(pull(body, kP + "p[1]/text()[3].1"), 12u);
  // What we and others sent before they knew of it counts on over the comment.
  EXPECT_EQ(pull(body, kP + "p[1]/text()[1].8"), 6u);
  // Not where an element ended the text: the comment is none of it.
  EXPECT_EQ(pull("<p>aaaa<em><!-- a --></em>bbbb</p>", kP + "p[1]/text()[1].6"), UINT32_MAX);
  // The page's start and the comment in one chunk or not.
  EXPECT_EQ(push("<p>" + std::string(300, 'x') + "<!--c-->y</p>", 300), kP + "p[1]/text()[2].0");
}

TEST_F(TextNodeRules, WhitespaceBesideACommentIsJudgedOnItsOwn) {
  EXPECT_EQ(push("<div>\n<!-- a -->\n<!-- b -->\n<p>x</p>\n<!-- c -->\ny</div>", 1), kP + "div[1]/text()[1].1");
  EXPECT_EQ(push("<p>\n<!-- a --><em>x</em> y</p>", 1), kP + "p[1]/text()[1].1");
  EXPECT_EQ(push("<p>x<!-- a --> <em>y</em> z</p>", 2), kP + "p[1]/text()[3].1");
  // Next to a block all of it goes, not only the part that touches the block.
  const std::string listed = "<div>x<br/> <!-- a --> <!-- b --> <p>y</p>z</div>";
  EXPECT_EQ(push(listed, 2), kP + "div[1]/text()[2].0");
  EXPECT_EQ(pull(listed, kP + "div[1]/text()[2].0"), 2u);
  const std::string between = "<div>x<br/> <!-- a --> <!-- b --> <b>y</b>z</div>";
  EXPECT_EQ(push(between, 2), kP + "div[1]/text()[5].0");
  for (const char* const node : {"2", "3", "4"}) {
    EXPECT_EQ(pull(between, kP + "div[1]/text()[" + node + "].0"), 1u) << node;
  }
  EXPECT_EQ(pull("<p>x<br/> <!-- a --> y</p>", kP + "p[1]/text()[2].0"), 1u);
}

TEST_F(TextNodeRules, ACdataSectionIsATextNode) {
  const std::string body = "<p>aaaa<![CDATA[ <b> & ]]>cccc</p>";
  EXPECT_EQ(push(body, 4), kP + "p[1]/text()[2].1");
  EXPECT_EQ(push(body, 8), kP + "p[1]/text()[3].0");
  EXPECT_EQ(pull(body, kP + "p[1]/text()[2].5"), 7u);
  EXPECT_EQ(pull(body, kP + "p[1]/text()[3].2"), 10u);
}

// An instruction is an empty inline element to crengine: whitespace after it does not begin the block.
TEST_F(TextNodeRules, AnInstructionIsAnInlineChild) {
  EXPECT_EQ(push("<p>one <?pb n=\"7\"?> two <em>x</em> three</p>", 3), kP + "p[1]/text()[2].1");
  const std::string body = "<p><?pb n=\"7\"?> <em>x</em> i00001 <!-- c --> <em>y</em><![CDATA[ ]]><b>z</b> tail</p>";
  EXPECT_EQ(push(body, 1), kP + "p[1]/text()[2].1");
  EXPECT_EQ(push(body, 9), kP + "p[1]/text()[5].1");
  EXPECT_EQ(push("<div><?pb?>  <p>in</p>  text</div>", 2), kP + "div[1]/text()[1].1");
}

// table, thead, tbody, tfoot and tr keep no text in crengine: stray text there names the element,
// because a text point would be a null XPointer (R4). A cell keeps its text point.
TEST_F(TextNodeRules, StrayTableTextPushesAsTheElementPath) {
  EXPECT_EQ(push("<table>stray<tr><td>x</td></tr></table>", 0), kP + "table[1]");
  EXPECT_EQ(push("<table><tr><td>cell text</td></tr></table>", 0), kP + "table[1]/tr[1]/td[1]/text()[1].0");
}

// crengine builds a tree of its own inside a formula, in which our path may not exist: the formula is named.
TEST_F(TextNodeRules, TextInAFormulaPushesAsTheFormula) {
  const std::string body =
      "<p>aa <math><mi>x</mi></math> bb <math><mfenced><mi>y</mi><mrow><mn>12</mn></mrow></mfenced></math> cc</p>";
  EXPECT_EQ(push(body, 2), kP + "p[1]/math[1]");
  EXPECT_EQ(push(body, 5), kP + "p[1]/math[2]");
  EXPECT_EQ(push(body, 7), kP + "p[1]/math[2]");
  EXPECT_EQ(push(body, 8), kP + "p[1]/text()[3].1");
  EXPECT_EQ(pull(body, kP + "p[1]/math[2]"), 5u);
  EXPECT_EQ(ChapterXPathIndexer::findXPathForProgress(syntheticBook(work, bookCount++, body), 0,
                                                      ProgressPpb(ProgressPpb::kWhole / 10 * 7)),
            kP + "p[1]/math[2]");
}

// crengine names and counts elements without their prefix. What the layout does not read as <style> or <body> is none
// here either, for both count the same text.
TEST_F(TextNodeRules, AnElementIsNamedWithoutItsPrefix) {
  EXPECT_EQ(push("<p>aa <m:math><m:mi>x</m:mi></m:math> bb</p>", 2), kP + "p[1]/math[1]");
  const std::string body = "<p>a<x:b>b</x:b><b>c</b></p><x:p>d</x:p><p>e</p>";
  EXPECT_EQ(push(body, 1), kP + "p[1]/b[1]/text()[1].0");
  EXPECT_EQ(push(body, 2), kP + "p[1]/b[2]/text()[1].0");
  EXPECT_EQ(push(body, 3), kP + "p[2]/text()[1].0");
  EXPECT_EQ(pull(body, kP + "p[3]/text()[1].0"), 4u);
  EXPECT_EQ(pull("<x:style>abc</x:style><p>d</p>", kP + "p[1]/text()[1].0"), 3u);
}

// Text directly inside an inline element is a text point inside it. Offset 5 is the 6th visible
// byte, the "w" of "words" (whitespace is not counted); in the span's text node "first " is 6
// codepoints, so the point is .6.
TEST_F(TextNodeRules, TextInsideASpanPushesAsATextPointInsideTheSpan) {
  const std::string body = "<p><span>first words and more words</span></p>";
  EXPECT_EQ(push(body, 5), kP + "p[1]/span[1]/text()[1].6");
  EXPECT_EQ(pull(body, kP + "p[1]/span[1]/text()[1].6"), 5u);
}

// R8: crengine cuts a text that is longer than 8192 characters in the source into several text nodes. The lengths of
// the nodes below are what KOReader's own engine (v2026.07.2-310) says of the same markup: a position past the end of a
// node is none there, and KOReader opens the book's first page.
struct LongText : TextNodeRules {
  // "a00001", "a00002", ...: six visible bytes each, so word i (from 1) is at offset 6 * (i - 1) plus what stands
  // before.
  static std::string words(const char letter, const int count, const std::string& between = " ") {
    std::string out;
    char word[8];
    for (int i = 1; i <= count; ++i) {
      snprintf(word, sizeof(word), "%c%05d", letter, i);
      out += (i > 1 ? between : "") + word;
    }
    return out;
  }
  static std::string point(const int node, const int codepoint, const std::string& element = "p[1]") {
    return kP + element + "/text()[" + std::to_string(node) + "]." + std::to_string(codepoint);
  }
  void expectBothWays(const std::string& body, const uint32_t offset, const std::string& position) {
    EXPECT_EQ(push(body, offset), position);
    EXPECT_EQ(pull(body, position), offset) << position;
  }
};

// 1,170 words of seven characters are 8,190: the 8,192nd is in the next one, which begins the second node.
TEST_F(LongText, IsCutBehindItsLastBlankBefore8192Characters) {
  const std::string body = "<p>" + words('a', 4000) + "</p>";
  expectBothWays(body, 0, point(1, 0));
  expectBothWays(body, 6 * 1169, point(1, 7 * 1169));
  expectBothWays(body, 6 * 1170, point(2, 0));
  expectBothWays(body, 6 * 1170 + 3, point(2, 3));  // in the word that was read before the cut was known
  expectBothWays(body, 6 * 1171, point(2, 7));
  expectBothWays(body, 6 * 2340, point(3, 0));
  expectBothWays(body, 6 * 3999, point(4, 7 * (3999 - 3510)));
  // The end of a node is where the next one begins, and the chapter's end that of the last.
  EXPECT_EQ(pull(body, point(1, 7 * 1170)), 6u * 1170);
  expectBothWays(body, 6 * 4000, point(4, 7 * (4000 - 3510) - 1));
}

// What counts is the source: "\r\n" is two characters there and one in the text, a reference as many as it is written
// with. The cut comes that much earlier in the text.
TEST_F(LongText, IsCutByItsSourceCharacters) {
  const std::string lines = "<p>" + words('a', 2500, "\r\n") + "</p>";
  expectBothWays(lines, 6 * 1023, point(1, 7 * 1023));
  expectBothWays(lines, 6 * 1024, point(2, 0));
  expectBothWays(lines, 6 * 2048, point(3, 0));

  std::string references = "<p>";
  for (int i = 1; i <= 2500; i += 2) {
    char pair[64];
    snprintf(pair, sizeof(pair), "b%05d&#8217; b%05d&amp; ", i, i + 1);
    references += pair;
  }
  references += "</p>";
  // A pair is 26 characters in the source, 16 in the text and 16 visible bytes, three of them the quotation mark's.
  expectBothWays(references, 16 * 314, point(1, 16 * 314));
  expectBothWays(references, 16 * 315, point(2, 0));
  expectBothWays(references, 16 * 945 + 9, point(4, 8));
}

TEST_F(LongText, WithoutABlankIsCutAt8192Characters) {
  const std::string whole(8192, 'c');
  expectBothWays("<p>" + whole + "</p>", 8191, point(1, 8191));
  expectBothWays("<p>" + whole + "</p>", 8192, point(1, 8192));
  expectBothWays("<p>" + whole + "d</p>", 8192, point(2, 0));
  // Nothing is left of it: the next text begins a node as any other does.
  expectBothWays("<p>" + std::string(8191, 'c') + " <i>e</i>f</p>", 8192, point(2, 0));
  // U+4E00 and on, three bytes each: no blank in the whole chapter.
  std::string han;
  for (int i = 0; i < 9000; ++i) {
    const int c = 0x4E00 + i;
    han += {static_cast<char>(0xE0 | (c >> 12)), static_cast<char>(0x80 | ((c >> 6) & 0x3F)),
            static_cast<char>(0x80 | (c & 0x3F))};
  }
  expectBothWays("<p>" + han + "</p>", 3 * 8191, point(1, 8191));
  expectBothWays("<p>" + han + "</p>", 3 * 8192, point(2, 0));
  expectBothWays("<p>" + han + "</p>", 3 * 8999, point(2, 807));
  // The cut goes through a reference: "&n" ends the first node there, and "bsp;" begins the second.
  const std::string tied = "<p>" + words('k', 1000, "&nbsp;") + "</p>";
  expectBothWays(tied, 8 * 682, point(1, 7 * 682));
  expectBothWays(tied, 8 * 683, point(2, 4));
}

// A long word behind the last blank begins the second node, and all of it was read before the cut.
TEST_F(LongText, IsCutFarBackWhereItsLastBlankStands) {
  const std::string body = "<p>" + words('f', 1000) + " " + std::string(3000, 'g') + " " + words('h', 300) + "</p>";
  expectBothWays(body, 6000, point(2, 0));
  expectBothWays(body, 6000 + 1000, point(2, 1000));
  expectBothWays(body, 6000 + 2500, point(2, 2500));
  expectBothWays(body, 6000 + 3000, point(2, 3001));
}

// <pre> keeps its text as it is, line ends of two characters included, which are one there too.
TEST_F(LongText, InPreIsCutAsWell) {
  const std::string body = "<pre>" + words('m', 2500, "\r\n") + "</pre>";
  expectBothWays(body, 6 * 1023, point(1, 7 * 1023, "pre[1]"));
  expectBothWays(body, 6 * 1024, point(2, 0, "pre[1]"));
  const std::string blanks = "<pre>" + words('m', 2500, "\n  ") + "</pre>";
  expectBothWays(blanks, 6 * 910, point(2, 0, "pre[1]"));  // 910 times nine are 8,190
}

// A text inside an element is a text of its own, whatever stands around it.
TEST_F(LongText, CountsInItsOwnElement) {
  const std::string body = "<div><p>" + words('a', 1000) + " <i>" + words('b', 1000) + "</i> " + words('c', 3000) +
                           "</p>" + words('d', 2000) + "</div>";
  expectBothWays(body, 6000, point(1, 0, "div[1]/p[1]/i[1]"));
  expectBothWays(body, 12000, point(2, 1, "div[1]/p[1]"));
  expectBothWays(body, 12000 + 6 * 1170, point(3, 0, "div[1]/p[1]"));
  expectBothWays(body, 30000 + 6 * 1170, point(2, 0, "div[1]"));
}

// Positions that were counted without the cut: what we pushed once, and what CrossPoint pushes.
TEST_F(LongText, APositionPastTheCutCountsOn) {
  const std::string body = "<p>" + words('a', 4000) + "</p>";
  EXPECT_EQ(pull(body, point(1, 7 * 1170)), 6u * 1170);
  EXPECT_EQ(pull(body, point(1, 7 * 1170 + 2)), 6u * 1170 + 2);
  EXPECT_EQ(pull(body, point(1, 7 * 1500)), 6u * 1500);
  EXPECT_EQ(pull(body, point(1, 7 * 3900 + 1)), 6u * 3900 + 1);
  // Past the end of the whole text there is nothing, and the paragraph is the place.
  EXPECT_EQ(pull(body, point(1, 7 * 4000 + 1)), UINT32_MAX);
}

// NBSP is a character, not whitespace, on both sides.
TEST_F(TextNodeRules, NbspIsACharacter) { EXPECT_EQ(push("<p>a&nbsp;&nbsp;b</p>", 5), kP + "p[1]/text()[1].3"); }

// The pull resolves the same numbering, so a KOReader text point lands where crengine meant.
TEST_F(TextNodeRules, ThePullUsesTheSameRules) {
  EXPECT_EQ(pull("<p>\n  <em>x</em> rest of it</p>", kP + "p[1]/text()[1].1"), 1u);
  EXPECT_EQ(pull("<p>Hello\n      world\n      again</p>", kP + "p[1]/text()[1].12"), 10u);
  EXPECT_EQ(pull("<pre>Hello\n      world</pre>", kP + "pre[1]/text()[1].12"), 5u);
  EXPECT_EQ(pull("<div>\n<p>a</p>\n<span>s</span>\nloose text</div>", kP + "div[1]/text()[1].1"), 2u);
}

// A 3-byte codepoint (U+2014) split by the SAX buffer's flush still names, and resolves to, the
// word after it. Sweeps the filler so the split lands wherever the parser's flush falls.
TEST_F(TextNodeRules, ACodepointSplitAtTheChunkBoundaryStillLandsExactly) {
  // The range brackets the SAX parser's 256-byte content flush; widen it if that buffer changes.
  for (int n = 240; n <= 272; ++n) {
    // "\xE2\x80\x94" is U+2014; the literal ends before "Dword" so D is not read as a hex digit.
    const std::string body = "<p>" + std::string(n, 'a') + "\xE2\x80\x94" + "Dword</p>";
    const std::string point = kP + "p[1]/text()[1]." + std::to_string(n + 1);
    EXPECT_EQ(push(body, static_cast<uint32_t>(n + 3)), point) << "n=" << n;
    EXPECT_EQ(pull(body, point), static_cast<uint32_t>(n + 3)) << "n=" << n;
  }
}

// A page that starts at the chapter's total (a last page holding only an image or spacing) has no
// text at or after its start: the push names the end of the last text node, which pulls back to
// the total. "last words" is 9 visible bytes and 10 collapsed codepoints.
TEST_F(TextNodeRules, AnOffsetAtTheChapterEndNamesTheEndOfTheLastText) {
  EXPECT_EQ(push("<p>last words</p>", 9), kP + "p[1]/text()[1].10");
  EXPECT_EQ(pull("<p>last words</p>", kP + "p[1]/text()[1].10"), 9u);
}

// A bare HTML <br> is not XML; the layout parser repairs it, and the mappers must parse the same
// tree: <br> is an empty element, so "two" is the paragraph's second text node.
TEST_F(TextNodeRules, ABareBrParsesLikeTheLayoutParser) {
  EXPECT_EQ(push("<p>one<br>two</p>", 3), kP + "p[1]/text()[2].0");
  EXPECT_EQ(pull("<p>one<br>two</p>", kP + "p[1]/text()[2].0"), 3u);
}

// Calibre output from some Kindle/MOBI sources keeps every paragraph in <div><span>, with only an
// empty <p id="filepos..."> per chapter (crosspoint-reader issue #3665). A push that counts only
// text inside <p>/<li> names that empty p[1], and KOReader opens the chapter's first page. Ours
// names whatever element holds the text; these pin that shape.
//
// Ported from crosspoint-reader PR #3923 ("fix(KOSync): resolve upload XPaths for text outside
// <p>/<li>", Brendan LeFebvre / @brendanlefebvre). The fixture markup and the text points are
// theirs; the offsets are recomputed for our rule, which counts no whitespace:
//   "3" 0 | "She drove" 1-8 | "back to D.C." 9-18 | U+201C 19-21, "Who?" 22-25, U+201D 26-28 | 29
const std::string kKindleDivSpan =
    "\n<p id=\"filepos1\" class=\"calibre1\"></p>\n"
    "<div class=\"calibre8\"><span class=\"calibre9\">3</span></div><div class=\"calibre10\"> </div>\n"
    "<div class=\"calibre12\"><span class=\"calibre6\"><span class=\"bold\">She drove</span> back to "
    "D.C.</span></div>\n"
    "<div class=\"calibre19\"><span class=\"calibre6\">\xE2\x80\x9CWho?\xE2\x80\x9D</span></div>\n";

// div[2] holds only a space, which is not a text node (R1), so "She drove" is in div[3]. The
// space before "back" follows an inline sibling and stays (R3), so "to" is codepoint 6.
TEST_F(TextNodeRules, KindleDivSpanTextPushesAsTextPointsInsideTheDivs) {
  EXPECT_EQ(push(kKindleDivSpan, 0), kP + "div[1]/span[1]/text()[1].0");
  EXPECT_EQ(push(kKindleDivSpan, 1), kP + "div[3]/span[1]/span[1]/text()[1].0");
  EXPECT_EQ(push(kKindleDivSpan, 13), kP + "div[3]/span[1]/text()[1].6");
  EXPECT_EQ(push(kKindleDivSpan, 19), kP + "div[4]/span[1]/text()[1].0");
}

TEST_F(TextNodeRules, KindleDivSpanTextPointsPullBackToTheSameText) {
  EXPECT_EQ(pull(kKindleDivSpan, kP + "div[1]/span[1]/text()[1].0"), 0u);
  EXPECT_EQ(pull(kKindleDivSpan, kP + "div[3]/span[1]/span[1]/text()[1].0"), 1u);
  EXPECT_EQ(pull(kKindleDivSpan, kP + "div[3]/span[1]/text()[1].6"), 13u);
  EXPECT_EQ(pull(kKindleDivSpan, kP + "div[4]/span[1]/text()[1].0"), 19u);
}

// The chapter's total names the end of the last text, not the trailing newline after it.
TEST_F(TextNodeRules, KindleDivSpanEndNamesTheEndOfTheLastText) {
  EXPECT_EQ(push(kKindleDivSpan, 29), kP + "div[4]/span[1]/text()[1].6");
}

// Text with no paragraph around it at all: straight in a div, or in the body. syntheticBook writes
// "<body>\n", so the body's text node is "\nHello world": the newline is not whitespace-only, so it
// stays, as one space (R2), and "w" is codepoint 7 (upstream's fixture had no newline: .6).
TEST_F(TextNodeRules, TextOutsideAnyParagraphIsATextPoint) {
  EXPECT_EQ(push("<div>not a paragraph or list item</div>", 0), kP + "div[1]/text()[1].0");
  EXPECT_EQ(push("Hello world", 5), kP + "text()[1].7");
  EXPECT_EQ(pull("Hello world", kP + "text()[1].7"), 5u);
}
}  // namespace
