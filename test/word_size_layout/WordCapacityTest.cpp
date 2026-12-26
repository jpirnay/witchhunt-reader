// The paragraph's word arrays grow to the parser's split capacity and no further.
//
// The parser splits a block on the token past its threshold (96, or the last split's kept line plus 48), so the
// block never holds more tokens than that, but for the few a ruby group may hold the split up. Doubling took the
// arrays of a span-per-word paragraph to 256 entries for at most 175 tokens: 33 B an entry on the device, at the
// build's heap peak (docs/text-shaping.md, "The shaped store's heap").
#include <Arduino.h>
#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

#include "../book_metadata_cache/AllocationRefusal.h"
#include "Epub/ParsedText.h"
#include "Epub/blocks/TextBlock.h"
#include "Epub/hyphenation/Hyphenator.h"
#include "GfxRenderer.h"

namespace {

ParsedText paragraph() { return ParsedText(false, false, BlockStyle{}, false); }

void addWords(ParsedText& text, const int count) {
  for (int i = 0; i < count; i++) text.addWord("w", EpdFontFamily::REGULAR);
}

TEST(WordCapacity, TheArraysStopAtTheSplitCapacity) {
  ParsedText text = paragraph();
  text.setSplitCapacity(97);
  addWords(text, 97);
  EXPECT_EQ(text.wordCapacity(), 97u);
}

TEST(WordCapacity, WithoutACapTheArraysDouble) {
  ParsedText text = paragraph();
  addWords(text, 97);
  EXPECT_EQ(text.wordCapacity(), 128u);
}

TEST(WordCapacity, AGroupThatHoldsTheSplitUpGrowsTheArraysBySixteens) {
  ParsedText text = paragraph();
  text.setSplitCapacity(97);
  addWords(text, 98);
  EXPECT_EQ(text.wordCapacity(), 112u);
  addWords(text, 15);  // 113
  EXPECT_EQ(text.wordCapacity(), 128u);
}

TEST(WordCapacity, ASplitThatKeepsALongLineRaisesTheCapacityToItsThreshold) {
  // A kept line of 97 tokens: the next split waits for 145, and the arrays grow to exactly 146.
  ParsedText text = paragraph();
  text.setSplitCapacity(97);
  addWords(text, 97);
  text.setSplitCapacity(146);
  addWords(text, 49);
  EXPECT_EQ(text.wordCapacity(), 146u);
}

TEST(WordCapacity, ACapBelowTheCapacityChangesNothingUntilTheArraysAreFull) {
  // A later split keeps a short line: the threshold falls back to 96 while the arrays hold 146. They keep what they
  // have, and grow by 16s only once a block fills them past the cap.
  ParsedText text = paragraph();
  text.setSplitCapacity(146);
  addWords(text, 146);
  ASSERT_EQ(text.wordCapacity(), 146u);
  text.setSplitCapacity(97);
  addWords(text, 1);
  EXPECT_EQ(text.wordCapacity(), 160u);
}

TEST(WordCapacity, ACellsArraysStartAtFourAndDouble) {
  // A table row holds every cell's arrays until it is laid out: a one-word cell reserves 4 entries, not 16.
  ParsedText cell(false, false);
  cell.setFirstWordReserve(ParsedText::kCellFirstWordReserve);
  addWords(cell, 1);
  EXPECT_EQ(cell.wordCapacity(), 4u);
  addWords(cell, 4);  // 5
  EXPECT_EQ(cell.wordCapacity(), 8u);
  addWords(cell, 12);  // 17
  EXPECT_EQ(cell.wordCapacity(), 32u);
}

TEST(WordCapacity, AParagraphsArraysStartAtSixteen) {
  ParsedText text = paragraph();
  addWords(text, 1);
  EXPECT_EQ(text.wordCapacity(), 16u);
}

// A word split at a line's end is two entries of the word arrays, and the parser lays a long block out when its arrays
// are full: the split has to grow them. It used to let them double, unasked: 4,656 B on the device, where a build goes
// on down to a largest free block of 3,584 B, and a refused allocation is a restart (X3, 2026-12-26).

constexpr int kFull = 97;                                      // a block at the parser's first threshold
constexpr size_t kDoubled = 2 * kFull * sizeof(std::string);   // what the X3 was refused
constexpr size_t kGrown = (kFull + 16) * sizeof(std::string);  // the word list with 16 more entries

// The largest free block the layout's checks see, for a scope.
class LargestFreeBlock {
 public:
  explicit LargestFreeBlock(const size_t bytes) : saved_(ESP.getMaxAllocHeap()) {
    ESP.setMaxAllocHeap(static_cast<uint32_t>(bytes));
  }
  ~LargestFreeBlock() { ESP.setMaxAllocHeap(saved_); }
  LargestFreeBlock(const LargestFreeBlock&) = delete;
  LargestFreeBlock& operator=(const LargestFreeBlock&) = delete;

 private:
  uint32_t saved_;
};

// The heap of a build that is short of memory: no block of `bytes` or more, for the layout's checks and in fact.
class ShortHeap {
 public:
  explicit ShortHeap(const size_t bytes) : seen_(bytes - 1), refused_(bytes) {}

 private:
  LargestFreeBlock seen_;
  AllocationRefusal refused_;
};

BlockStyle noIndent() {
  BlockStyle style;
  style.textIndent = 0;
  style.textIndentDefined = true;
  return style;
}

// The lines of `text` at `width`, a string each, their words with a space between.
std::vector<std::string> linesOf(ParsedText& text, const uint16_t width) {
  const GfxRenderer renderer;
  std::vector<std::string> lines;
  text.layoutAndExtractLines(renderer, 1, width, [&](std::unique_ptr<TextBlock> line, bool, bool) {
    std::string words;
    for (size_t i = 0; i < line->wordCount(); ++i) {
      if (i > 0) words += ' ';
      words += line->wordText(static_cast<uint16_t>(i));
    }
    lines.push_back(std::move(words));
    return ParsedText::LineProcessResult::Accepted;
  });
  return lines;
}

// Every letter of the lines, without the spaces and hyphens the layout put there.
std::string lettersOf(const std::vector<std::string>& lines) {
  std::string letters;
  for (const std::string& line : lines) {
    for (const char c : line) {
      if (c != ' ' && c != '-') letters += c;
    }
  }
  return letters;
}

// A full block of a paragraph the parser splits: `first`, then words of one letter.
ParsedText fullBlock(const bool hyphenation, const std::string& first) {
  ParsedText text(false, hyphenation, noIndent(), false);
  text.setSplitCapacity(kFull);
  text.addWord(first, EpdFontFamily::REGULAR);
  addWords(text, kFull - 1);
  return text;
}

TEST(WordCapacity, ASplitWordGrowsFullArraysBySixteen) {
  for (const bool hyphenation : {false, true}) {
    SCOPED_TRACE(hyphenation);
    ParsedText text = fullBlock(hyphenation, "abcdefghijklmnop");  // 160 px in a line of 100
    ASSERT_EQ(text.wordCapacity(), static_cast<size_t>(kFull));
    std::vector<std::string> lines;
    {
      const ShortHeap heap(kGrown + 17);  // the grown list and the allocator's 16 B
      ASSERT_NO_THROW(lines = linesOf(text, 100));
    }
    EXPECT_EQ(text.wordCapacity(), static_cast<size_t>(kFull + 16));
    ASSERT_GT(lines.size(), 1u);
    EXPECT_EQ(lines[0].back(), '-') << lines[0];
    EXPECT_EQ(lettersOf(lines), "abcdefghijklmnop" + std::string(kFull - 1, 'w'));
  }
}

// The lists grow one after another, and each needs only its own block: their sum, asked of one block, refused a split
// on the device that had the room (a std::string is 24 B there and 32 B here, so the words cannot show it here).
TEST(WordCapacity, ASplitAsksForNoMoreThanItsLargestList) {
  ParsedText text(false, true, noIndent(), false);
  text.addWord("abcdefghijklmnop", EpdFontFamily::REGULAR);
  addWords(text, kFull - 1);
  ASSERT_EQ(text.wordCapacity(), 128u);  // the words have room: the pass's own lists, at 97 entries, are what grows
  std::vector<std::string> lines;
  {
    const LargestFreeBlock block((kFull + 16) * sizeof(int) + 16);  // the gaps between the words
    lines = linesOf(text, 100);
  }
  ASSERT_GT(lines.size(), 1u);
  EXPECT_EQ(lines[0].back(), '-') << lines[0];
  EXPECT_EQ(lettersOf(lines), "abcdefghijklmnop" + std::string(kFull - 1, 'w'));
}

TEST(WordCapacity, WithoutRoomForItsRestAWordStaysWhole) {
  for (const bool hyphenation : {false, true}) {
    SCOPED_TRACE(hyphenation);
    ParsedText text = fullBlock(hyphenation, "abcdefghijklmnop");
    bool degraded = false;
    text.setShapingLatch(&degraded);
    std::vector<std::string> lines;
    {
      const ShortHeap heap(kGrown);
      ASSERT_NO_THROW(lines = linesOf(text, 100));
    }
    EXPECT_EQ(text.wordCapacity(), static_cast<size_t>(kFull));
    ASSERT_GT(lines.size(), 1u);
    EXPECT_EQ(lines[0], "abcdefghijklmnop");
    EXPECT_EQ(lettersOf(lines), "abcdefghijklmnop" + std::string(kFull - 1, 'w'));
    EXPECT_TRUE(degraded);  // the chapter is laid out again with more memory
  }
}

// As many splits as a narrow column makes of a block of long words: the arrays grow more than once, and the lines are
// those of a heap with room for everything.
TEST(WordCapacity, ManySplitsInAFullBlockLayOutAsWithRoom) {
  Hyphenator::setPreferredLanguage("en");
  const auto block = [] {
    ParsedText text(false, true, noIndent(), false);
    text.setSplitCapacity(kFull);
    for (int i = 0; i < kFull; ++i) text.addWord(i % 2 ? "representation" : "hyphenation", EpdFontFamily::REGULAR);
    return text;
  };
  ParsedText roomy = block();
  const std::vector<std::string> expected = linesOf(roomy, 160);
  int splits = 0;
  for (const std::string& line : expected) splits += line.back() == '-';
  EXPECT_GT(splits, 16);  // past one growth

  ParsedText tight = block();
  std::vector<std::string> lines;
  {
    const ShortHeap heap(kDoubled);
    ASSERT_NO_THROW(lines = linesOf(tight, 160));
  }
  EXPECT_EQ(lines, expected);
  Hyphenator::setPreferredLanguage("");
}

// Bionic Reading makes a token of each part of a word: its bold start, its rest, and the punctuation inside it.

ParsedText bionicBlock(const std::string& word) {
  ParsedText text(false, false, noIndent(), /*bionicReadingEnabled=*/true);
  text.setSplitCapacity(kFull);
  for (int i = 0; i < kFull; ++i) text.addWord(word, EpdFontFamily::REGULAR);
  return text;
}

std::string repeated(const std::string& word, const int times) {
  std::string out;
  for (int i = 0; i < times; ++i) out += word;
  return out;
}

// "well+read" is five tokens. Room for two a word was reserved, and past it the list doubled, unasked.
TEST(WordCapacity, BionicReadingAsksForTheTokensItMakes) {
  constexpr int kTokens = 5 * kFull;
  ParsedText text = bionicBlock("well+read");
  bool degraded = false;
  text.setShapingLatch(&degraded);
  std::vector<std::string> lines;
  {
    const ShortHeap heap(kTokens * sizeof(std::string) + 17);
    ASSERT_NO_THROW(lines = linesOf(text, 200));
  }
  EXPECT_EQ(lettersOf(lines), repeated("well+read", kFull));
  ASSERT_FALSE(lines.empty());
  EXPECT_EQ(lines[0].substr(0, 13), "we ll + re ad");
  EXPECT_FALSE(degraded);
}

TEST(WordCapacity, WithoutRoomBionicReadingLeavesTheWordsPlain) {
  constexpr int kTokens = 5 * kFull;
  ParsedText text = bionicBlock("well+read");
  bool degraded = false;
  text.setShapingLatch(&degraded);
  std::vector<std::string> lines;
  {
    const ShortHeap heap(kTokens * sizeof(std::string));
    ASSERT_NO_THROW(lines = linesOf(text, 200));
  }
  EXPECT_EQ(lettersOf(lines), repeated("well+read", kFull));
  ASSERT_FALSE(lines.empty());
  EXPECT_EQ(lines[0].substr(0, 9), "well+read");
  EXPECT_TRUE(degraded);  // the chapter is laid out again with more memory
}

// The pass that lays the tokens out fills lists of its own, unasked: with room for the tokens alone it aborted there.
TEST(WordCapacity, BionicReadingLeavesTheHeapForThePassAfterIt) {
  const auto plainWith = [](const uint32_t freeHeap) {
    ParsedText text = bionicBlock("well+read");
    bool degraded = false;
    text.setShapingLatch(&degraded);
    const uint32_t saved = ESP.getFreeHeap();
    ESP.setFreeHeap(freeHeap);
    const std::vector<std::string> lines = linesOf(text, 200);
    ESP.setFreeHeap(saved);
    EXPECT_EQ(lettersOf(lines), repeated("well+read", kFull));
    const bool plain = !lines.empty() && lines[0].substr(0, 9) == "well+read";
    EXPECT_EQ(plain, degraded);
    return plain;
  };
  constexpr uint32_t kTokens = 5 * kFull;
  constexpr uint32_t kWordLists =
      kTokens * (sizeof(std::string) + sizeof(EpdFontFamily::Style) + sizeof(TextBlock::WordSize) + sizeof(uint32_t) +
                 sizeof(TokenBoundary::Boundary));
  EXPECT_TRUE(plainWith(kWordLists + 5 * 1024)) << "the pass's lists take " << 24 * kTokens << " B on the device";
  EXPECT_FALSE(plainWith(kWordLists + 40 * kTokens + 5 * 1024));
}

// The words a long block's split kept are tokens already; the ones that follow join them.
TEST(WordCapacity, BionicReadingGoesOnAfterTheWordsASplitKept) {
  const auto layOutInTwo = [](ParsedText& text, std::vector<std::string>& lines) {
    const GfxRenderer renderer;
    const auto collect = [&](std::unique_ptr<TextBlock> line, bool, bool) {
      for (uint16_t i = 0; i < line->wordCount(); ++i) lines.push_back(line->wordText(i));
      return ParsedText::LineProcessResult::Accepted;
    };
    text.layoutAndExtractLines(renderer, 1, 200, collect, /*includeLastLine=*/false);
    ASSERT_GT(text.size(), 0u);
    text.addWord("reading", EpdFontFamily::REGULAR);
    text.layoutAndExtractLines(renderer, 1, 200, collect);
  };
  ParsedText text = bionicBlock("word");
  std::vector<std::string> tokens;
  ASSERT_NO_FATAL_FAILURE(layOutInTwo(text, tokens));
  ASSERT_EQ(tokens.size(), 2u * kFull + 2);
  for (int i = 0; i < kFull; ++i) {
    ASSERT_EQ(tokens[2 * i], "wo") << i;
    ASSERT_EQ(tokens[2 * i + 1], "rd") << i;
  }
  EXPECT_EQ(tokens[2 * kFull], "read");
  EXPECT_EQ(tokens[2 * kFull + 1], "ing");
}

// A table cell is laid out from a copy of its words, so that its row can still go out as paragraphs. The copy was
// taken unasked: 6,144 B for the longest cell on the device.
TEST(WordCapacity, WithoutRoomForItsCopyACellIsNotLaidOut) {
  ParsedText cell(false, false, noIndent());
  addWords(cell, kFull);
  const GfxRenderer renderer;
  int lines = 0;
  const auto count = [&](std::unique_ptr<TextBlock>, bool, bool) {
    ++lines;
    return ParsedText::LineProcessResult::Accepted;
  };
  const auto layOut = [&] {
    return cell.layoutAndExtractLines(renderer, 1, 100, count, true, 0, 0, /*preserveSource=*/true);
  };
  bool laidOut = true;
  {
    const ShortHeap heap(kFull * sizeof(std::string) + 16);
    ASSERT_NO_THROW(laidOut = layOut());
  }
  EXPECT_FALSE(laidOut);
  EXPECT_EQ(lines, 0);
  EXPECT_EQ(cell.size(), static_cast<size_t>(kFull));
  {
    const ShortHeap heap(kFull * sizeof(std::string) + 17);
    ASSERT_NO_THROW(laidOut = layOut());
  }
  EXPECT_TRUE(laidOut);
  EXPECT_GT(lines, 1);
  EXPECT_EQ(cell.size(), static_cast<size_t>(kFull));
}

// Words past a std::string's own 15 characters are a block each in the copy: small, but the heap has to hold them all.
TEST(WordCapacity, ACellsCopyLeavesTheHeapForItsLayout) {
  ParsedText cell(false, false, noIndent());
  for (int i = 0; i < 40; ++i) cell.addWord(std::string(100, 'w'), EpdFontFamily::REGULAR);
  const GfxRenderer renderer;
  const auto drop = [](std::unique_ptr<TextBlock>, bool, bool) { return ParsedText::LineProcessResult::Accepted; };
  const uint32_t saved = ESP.getFreeHeap();
  ESP.setFreeHeap(8 * 1024);  // the copy takes 40 x (32 + 101) B and more
  const bool tight = cell.layoutAndExtractLines(renderer, 1, 1200, drop, true, 0, 0, /*preserveSource=*/true);
  ESP.setFreeHeap(16 * 1024);
  const bool roomy = cell.layoutAndExtractLines(renderer, 1, 1200, drop, true, 0, 0, /*preserveSource=*/true);
  ESP.setFreeHeap(saved);
  EXPECT_FALSE(tight);
  EXPECT_TRUE(roomy);
}

}  // namespace
