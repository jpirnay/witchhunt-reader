#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "PlainWords.h"

namespace {

// The words plain_words::forEach finds in `line`, as strings.
std::vector<std::string> wordsOf(const std::string& line) {
  std::vector<std::string> words;
  plain_words::forEach(line.c_str(), line.size(),
                       [&](const size_t start, const size_t end) { words.emplace_back(line, start, end - start); });
  return words;
}

using Words = std::vector<std::string>;

TEST(PlainWords, SplitsAtBlanks) {
  EXPECT_EQ(wordsOf("the quick  brown\tfox"), (Words{"the", "quick", "brown", "fox"}));
}

TEST(PlainWords, SkipsBlanksAtTheEnds) { EXPECT_EQ(wordsOf("  (noun) a word. \r"), (Words{"(noun)", "a", "word."})); }

TEST(PlainWords, NothingInABlankLine) {
  EXPECT_TRUE(wordsOf("").empty());
  EXPECT_TRUE(wordsOf(" \t ").empty());
}

// Han and kana have no spaces to end a word: each character is one, as on a book page.
TEST(PlainWords, HanAndKanaAreAWordPerCharacter) { EXPECT_EQ(wordsOf("漢字かな"), (Words{"漢", "字", "か", "な"})); }

TEST(PlainWords, LatinBesideHanStaysWhole) {
  EXPECT_EQ(wordsOf("日本語text漢"), (Words{"日", "本", "語", "text", "漢"}));
  EXPECT_EQ(wordsOf("see 中文."), (Words{"see", "中", "文", "."}));
}

// Hangul is written with spaces between its words.
TEST(PlainWords, HangulWordsStayWhole) { EXPECT_EQ(wordsOf("한국어 단어"), (Words{"한국어", "단어"})); }

// Only the first `length` bytes are the line: a word that runs on past them ends there.
TEST(PlainWords, StopsAtTheLength) {
  const std::string text = "alpha beta";
  std::vector<std::string> words;
  plain_words::forEach(text.c_str(), 7,
                       [&](const size_t start, const size_t end) { words.emplace_back(text, start, end - start); });
  EXPECT_EQ(words, (Words{"alpha", "b"}));
}

// A codepoint the length cuts is not read past it.
TEST(PlainWords, ACutCodepointEndsAtTheLength) {
  const std::string text = "ab漢";  // 漢 is three bytes
  std::vector<std::pair<size_t, size_t>> spans;
  plain_words::forEach(text.c_str(), 3, [&](const size_t start, const size_t end) { spans.emplace_back(start, end); });
  ASSERT_EQ(spans.size(), 2u);
  EXPECT_EQ(spans[0], (std::pair<size_t, size_t>{0, 2}));
  EXPECT_EQ(spans[1], (std::pair<size_t, size_t>{2, 3}));
}

}  // namespace
