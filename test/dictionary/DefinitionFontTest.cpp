#include <gtest/gtest.h>

#include <cstdint>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "DefinitionFont.h"

namespace {

constexpr int DICTIONARY = 1;
constexpr int BOOK = 2;

// Two fonts by the code points each draws, and every question asked of the book's.
struct Fonts {
  Fonts(std::set<uint32_t> dictionaryHas, std::set<uint32_t> bookHas)
      : dictionary(std::move(dictionaryHas)), book(std::move(bookHas)) {}

  std::set<uint32_t> dictionary;
  std::set<uint32_t> book;
  std::vector<uint32_t> askedOfBook;

  bool has(const int font, const uint32_t cp) {
    if (font == BOOK) askedOfBook.push_back(cp);
    return (font == DICTIONARY ? dictionary : book).count(cp) != 0;
  }

  int choose(const std::string& text) {
    return definition_font::choose(text.c_str(), DICTIONARY, BOOK,
                                   [this](const int font, const uint32_t cp) { return has(font, cp); });
  }
};

std::set<uint32_t> range(const uint32_t first, const uint32_t last) {
  std::set<uint32_t> out;
  for (uint32_t cp = first; cp <= last; ++cp) out.insert(cp);
  return out;
}

std::set<uint32_t> joined(std::set<uint32_t> a, const std::set<uint32_t>& b) {
  a.insert(b.begin(), b.end());
  return a;
}

// Built-in Noto Sans 14 in the large: Latin, the phonetic alphabet, Cyrillic, no Myanmar and no arrows.
const std::set<uint32_t> NOTO_SANS_14 = joined(joined(range(0x20, 0x24F), range(0x250, 0x2FF)), range(0x400, 0x4FF));
// The reader's Noto Sans Myanmar: Latin and Myanmar, arrows too, and no phonetic alphabet.
const std::set<uint32_t> NOTO_SANS_MYANMAR = joined(joined(range(0x20, 0x24F), range(0x1000, 0x109F)), {0x2192});

// The entry of #1080: an English headword with its pronunciation, then its Burmese meaning.
const std::string FOLKLORE = "folklore /ˈfəʊklɔː(r)/ n [U]\nရိုးရာ";

}  // namespace

TEST(DefinitionFont, ABurmeseDefinitionGoesToTheBookFontThatHasIt) {
  Fonts fonts{NOTO_SANS_14, NOTO_SANS_MYANMAR};
  EXPECT_EQ(BOOK, fonts.choose(FOLKLORE));
}

TEST(DefinitionFont, ADefinitionTheDictionaryFontDrawsStaysInIt) {
  Fonts fonts{NOTO_SANS_14, NOTO_SANS_MYANMAR};
  EXPECT_EQ(DICTIONARY, fonts.choose("folklore /ˈfəʊklɔː(r)/ n [U] traditional stories"));
  EXPECT_TRUE(fonts.askedOfBook.empty());
}

TEST(DefinitionFont, ABookFontWithoutTheScriptChangesNothing) {
  Fonts fonts{NOTO_SANS_14, range(0x20, 0x24F)};
  EXPECT_EQ(DICTIONARY, fonts.choose(FOLKLORE));
}

TEST(DefinitionFont, TheSameFontNeedsNoScan) {
  Fonts fonts{NOTO_SANS_14, NOTO_SANS_MYANMAR};
  EXPECT_EQ(BOOK, definition_font::choose(FOLKLORE.c_str(), BOOK, BOOK,
                                          [&fonts](const int font, const uint32_t cp) { return fonts.has(font, cp); }));
  EXPECT_TRUE(fonts.askedOfBook.empty());
}

// An arrow, a star or a box-drawing line the dictionary font lacks would take the whole entry, and with it the
// phonetic alphabet, to a font that may lack that: a mark is drawn as a stand-in or a box, a pronunciation is not.
TEST(DefinitionFont, SymbolsAndPrivateUseAreNoReasonToChange) {
  Fonts fonts{NOTO_SANS_14, joined(NOTO_SANS_MYANMAR, {0x2605, 0x2500, 0xE000, 0x1F600, 0x3001, 0x2E3A})};
  EXPECT_EQ(DICTIONARY, fonts.choose("run → see ★ ──  \U0001F600 、 ⸺"));
  EXPECT_TRUE(fonts.askedOfBook.empty());
}

TEST(DefinitionFont, AScriptLetterAfterTheSymbolsDecides) {
  Fonts fonts{NOTO_SANS_14, NOTO_SANS_MYANMAR};
  EXPECT_EQ(BOOK, fonts.choose("→ ★ ရ"));
}

TEST(DefinitionFont, EachMissingLetterIsAskedOnceAndOnlyAFewAreAsked) {
  // Greek the dictionary font lacks and the book's lacks too: a long definition in it asks a handful, not every letter.
  Fonts fonts{NOTO_SANS_14, range(0x20, 0x24F)};
  std::string greek;
  for (int repeat = 0; repeat < 3; ++repeat) {
    for (uint32_t cp = 0x3B1; cp <= 0x3C9; ++cp) utf8AppendCodepoint(greek, cp);
  }
  EXPECT_EQ(DICTIONARY, fonts.choose(greek));
  const std::set<uint32_t> distinct(fonts.askedOfBook.begin(), fonts.askedOfBook.end());
  EXPECT_EQ(distinct.size(), fonts.askedOfBook.size());
  EXPECT_GT(fonts.askedOfBook.size(), 1u);
  EXPECT_LE(fonts.askedOfBook.size(), definition_font::MAX_ASKED);
}

TEST(DefinitionFont, IgnorablesAndControlsAreSkipped) {
  // A zero-width joiner and a byte-order mark draw nothing in any font.
  Fonts fonts{NOTO_SANS_14, joined(NOTO_SANS_MYANMAR, {0x200D, 0xFEFF})};
  EXPECT_EQ(DICTIONARY, fonts.choose("a‍b﻿c\n\t"));
  EXPECT_TRUE(fonts.askedOfBook.empty());
}
