// What block a line of Markdown starts (MdLine), what an open fence makes of a line (MdFence), and how a file comes
// apart into lines (MdLines).
#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "MdLine.h"
#include "MdLines.h"
#include "TxtUtf8.h"

namespace {

MdBlock blockOf(const std::string& line) { return MdLine::classify(line).block; }
std::string contentOf(const std::string& line) { return std::string(MdLine::classify(line).content); }

TEST(MdLine, Blank) {
  EXPECT_EQ(blockOf(""), MdBlock::Blank);
  EXPECT_EQ(blockOf(" \t "), MdBlock::Blank);
  EXPECT_EQ(blockOf("　　"), MdBlock::Blank) << "a Chinese file's empty line can hold its indent";
  EXPECT_EQ(blockOf("　　字"), MdBlock::Text);
}

TEST(MdLine, Heading) {
  EXPECT_EQ(blockOf("# One"), MdBlock::Heading);
  EXPECT_EQ(MdLine::classify("# One").number, 1);
  EXPECT_EQ(MdLine::classify("###### Six").number, 6);
  EXPECT_EQ(blockOf("####### Seven"), MdBlock::Text);
  EXPECT_EQ(blockOf("#hashtag"), MdBlock::Text);
  EXPECT_EQ(blockOf("#"), MdBlock::Heading);
  EXPECT_EQ(contentOf("##  Two  "), "Two");
}

TEST(MdLine, TheMarksThatCloseAHeadingGo) {
  EXPECT_EQ(contentOf("## Two ##"), "Two");
  EXPECT_EQ(contentOf("## Two ####  "), "Two");
  EXPECT_EQ(contentOf("# C#"), "C#") << "it is part of the word";
  EXPECT_EQ(contentOf("# #"), "");
}

// A comment in code set off by four spaces would start a page of its own.
TEST(MdLine, AnIndentedHeadingIsNotInTheToc) {
  EXPECT_TRUE(MdLine::classify("# a").inToc());
  EXPECT_TRUE(MdLine::classify("   # a").inToc());
  EXPECT_FALSE(MdLine::classify("    # a").inToc());
  EXPECT_FALSE(MdLine::classify("\t# a").inToc());
  EXPECT_FALSE(MdLine::classify("> # a").inToc());
  EXPECT_FALSE(MdLine::classify("- # a").inToc());
}

TEST(MdLine, Rule) {
  for (const char* line : {"---", "***", "___", "- - -", " * * * ", "----------"}) {
    EXPECT_EQ(blockOf(line), MdBlock::Rule) << line;
  }
  EXPECT_EQ(blockOf("--"), MdBlock::Text);
  EXPECT_EQ(blockOf("--*"), MdBlock::Text);
  EXPECT_EQ(blockOf("--- a"), MdBlock::Text);
}

TEST(MdLine, Bullet) {
  for (const char* line : {"- a", "* a", "+ a", "-\ta"}) {
    EXPECT_EQ(blockOf(line), MdBlock::Bullet) << line;
    EXPECT_EQ(contentOf(line), "a") << line;
  }
  EXPECT_EQ(blockOf("-"), MdBlock::Bullet);
  EXPECT_EQ(blockOf("-a"), MdBlock::Text);
  EXPECT_EQ(blockOf("*a*"), MdBlock::Text);
}

TEST(MdLine, Numbered) {
  EXPECT_EQ(blockOf("1. a"), MdBlock::Numbered);
  EXPECT_EQ(blockOf("12) a"), MdBlock::Numbered);
  EXPECT_EQ(MdLine::classify("123. a").number, 123);
  EXPECT_EQ(contentOf("1. a"), "a");
  EXPECT_EQ(blockOf("1984. a"), MdBlock::Text) << "rather a year than an item";
  EXPECT_EQ(blockOf("1.5 a"), MdBlock::Text);
}

TEST(MdLine, Columns) {
  const MdLine item = MdLine::classify("  - a");
  EXPECT_EQ(item.column, 2);
  EXPECT_EQ(item.contentColumn, 4);
  EXPECT_EQ(MdLine::classify("10. a").contentColumn, 4);
  EXPECT_EQ(MdLine::classify("\t- a").column, 4);
  EXPECT_EQ(MdLine::classify("  \t- a").column, 4) << "a tab goes to the next stop";
  EXPECT_EQ(MdLine::classify("a", 6).column, 6);
}

TEST(MdLine, Quote) {
  EXPECT_EQ(blockOf("> a"), MdBlock::Quote);
  EXPECT_EQ(contentOf("> a"), "a");
  EXPECT_EQ(contentOf(">a"), "a");
  EXPECT_EQ(contentOf(">   a"), "  a") << "one space is the mark's";
}

TEST(MdLine, Fence) {
  const MdLine fence = MdLine::classify("```bash");
  EXPECT_EQ(fence.block, MdBlock::Fence);
  EXPECT_EQ(fence.mark, '`');
  EXPECT_EQ(fence.number, 3);
  EXPECT_EQ(MdLine::classify("~~~~").number, 4);
  EXPECT_EQ(blockOf("      ```"), MdBlock::Fence) << "in a list it can be set in as far as the list wants";
  EXPECT_EQ(blockOf("``"), MdBlock::Text);
  EXPECT_EQ(blockOf("```code``` in a line"), MdBlock::Text);
}

TEST(MdLine, TableRow) {
  EXPECT_EQ(blockOf("| a | b |"), MdBlock::TableRow);
  EXPECT_FALSE(MdLine::classify("| a | b |").isTableSeparator());
  EXPECT_TRUE(MdLine::classify("| --- | --- |").isTableSeparator());
  EXPECT_TRUE(MdLine::classify("| :--- | :---: | ---: |").isTableSeparator());
  EXPECT_FALSE(MdLine::classify("| | |").isTableSeparator());
  EXPECT_TRUE(MdLine::classify(":-- | --:").isTableSeparator());
  EXPECT_FALSE(MdLine::classify("---").isTableSeparator());
}

TEST(MdLine, Innermost) {
  int quotes = 0;
  EXPECT_EQ(MdLine::classify("> - > ```").innermost(&quotes).block, MdBlock::Fence);
  EXPECT_EQ(quotes, 2);
  EXPECT_EQ(MdLine::classify("1. # a").innermost(&quotes).block, MdBlock::Heading);
  EXPECT_EQ(quotes, 0);
  EXPECT_EQ(MdLine::classify("a").innermost(&quotes).block, MdBlock::Text);
}

// --- fences ---------------------------------------------------------------------------------------------------------

MdFence fenceOf(const std::string& line) {
  int quotes = 0;
  const MdLine innermost = MdLine::classify(line).innermost(&quotes);
  EXPECT_EQ(innermost.block, MdBlock::Fence) << line;
  return MdFence(innermost, quotes);
}

MdFence::Says says(const MdFence& fence, std::string_view line) { return fence.read(line); }

TEST(MdFence, EndsAtOneAsLongOfItsOwnKind) {
  const MdFence fence = fenceOf("````markdown");
  EXPECT_EQ(says(fence, "```"), MdFence::Says::Code);
  EXPECT_EQ(says(fence, "~~~~"), MdFence::Says::Code);
  EXPECT_EQ(says(fence, "````bash"), MdFence::Says::Code);
  EXPECT_EQ(says(fence, ""), MdFence::Says::Code);
  EXPECT_EQ(says(fence, "````"), MdFence::Says::End);
  EXPECT_EQ(says(fence, "  `````  "), MdFence::Says::End);
}

TEST(MdFence, InAQuoteItEndsWithTheQuote) {
  const MdFence fence = fenceOf("> ~~~");
  std::string_view line = "> x > y";
  EXPECT_EQ(fence.read(line), MdFence::Says::Code);
  EXPECT_EQ(line, "x > y");
  EXPECT_EQ(says(fence, "> ~~~"), MdFence::Says::End);
  EXPECT_EQ(says(fence, "text"), MdFence::Says::Outside);
  EXPECT_EQ(says(fence, ""), MdFence::Says::Outside);
}

TEST(MdFence, AsTheStateOfARange) {
  EXPECT_EQ(MdFence().state(), 0);
  EXPECT_FALSE(MdFence::fromState(0).isOpen());
  for (const char* line : {"```", "~~~~~", "`````"}) {
    const MdFence fence = fenceOf(line);
    const MdFence again = MdFence::fromState(fence.state());
    EXPECT_TRUE(again.isOpen());
    EXPECT_EQ(says(again, line), MdFence::Says::End) << line;
    EXPECT_EQ(says(again, std::string_view(line).substr(1)), MdFence::Says::Code) << line;
  }
  EXPECT_EQ(fenceOf("> ```").state(), 0) << "a range does not start in a quote";
}

// --- lines ----------------------------------------------------------------------------------------------------------

struct Piece {
  std::string text;
  uint32_t begin;
  bool first, last;
  bool operator==(const Piece&) const = default;
};

std::vector<Piece> pieces(const std::string& text, const uint32_t begin = 0) {
  std::vector<Piece> out;
  const auto lines = std::make_unique<MdLines>(begin);
  const auto take = [&out](const MdLines::Piece& piece) {
    out.push_back({std::string(piece.text), piece.begin, piece.first, piece.last});
  };
  TxtUtf8 utf8;
  const auto push = [&](const uint32_t cp, const uint8_t bytes) { lines->push(cp, bytes, take); };
  for (const char c : text) utf8.push(static_cast<uint8_t>(c), push);
  utf8.finish(push);
  lines->finish(take);
  return out;
}

using Pieces = std::vector<Piece>;

TEST(MdLines, LineEnds) {
  EXPECT_EQ(pieces("a\nb\r\nc\rd"),
            (Pieces{{"a", 0, true, true}, {"b", 2, true, true}, {"c", 5, true, true}, {"d", 7, true, true}}));
  EXPECT_EQ(pieces("a\n\n"), (Pieces{{"a", 0, true, true}, {"", 2, true, true}}));
  EXPECT_EQ(pieces("a\r\n", 10), (Pieces{{"a", 10, true, true}}));
  EXPECT_TRUE(pieces("").empty());
}

TEST(MdLines, WhatIsNotText) {
  EXPECT_EQ(pieces(std::string("a\0b", 3)), (Pieces{{"ab", 0, true, true}}));
  EXPECT_EQ(pieces("\xEF\xBB\xBF# a"), (Pieces{{"# a", 0, true, true}}));
  EXPECT_EQ(pieces("a\xFF\x01"
                   "b"),
            (Pieces{{"a� b", 0, true, true}}));
}

TEST(MdLines, ALongLineComesInPiecesCutAfterASpace) {
  const std::string word(1000, 'a');
  EXPECT_EQ(pieces(word + " " + word + " " + word + "\nb"),
            (Pieces{{word + " " + word + " ", 0, true, false}, {word, 2002, false, true}, {"b", 3003, true, true}}));
}

TEST(MdLines, AWordLongerThanTheBufferIsCutBetweenCharacters) {
  std::string word;
  for (int i = 0; i < 1000; ++i) word += "字";
  const Pieces got = pieces(word);
  ASSERT_EQ(got.size(), 2u);
  EXPECT_EQ(got[0].text.size(), MdLines::kBytes / 3 * 3);
  EXPECT_EQ(got[1].begin, got[0].text.size());
  EXPECT_EQ(got[0].text + got[1].text, word);
}

// "# " and a page of Chinese: the first piece has to hold some of the heading.
TEST(MdLines, ASpaceInTheFirstHalfIsNoPlaceToCut) {
  const Pieces got = pieces("# " + std::string(3000, 'a'));
  ASSERT_EQ(got.size(), 2u);
  EXPECT_EQ(got[0].text.size(), MdLines::kBytes);
}

}  // namespace
