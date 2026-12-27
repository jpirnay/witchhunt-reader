// StyleMemo: the styles a chapter build remembers, and what they take from the heap. Its own binary: it replaces
// operator new to count the bytes held.
#include <gtest/gtest.h>

#include <cstdlib>
#include <new>
#include <string>
#include <unordered_set>

#include "Epub/Epub/css/StyleMemo.h"

namespace {

size_t g_held = 0;
bool g_refuse = false;

void* take(const size_t bytes) {
  if (g_refuse) return nullptr;
  auto* block = static_cast<size_t*>(std::malloc(bytes + 2 * sizeof(size_t)));
  if (block == nullptr) return nullptr;
  *block = bytes;
  g_held += bytes;
  return block + 2;
}

void give(void* p) {
  if (p == nullptr) return;
  size_t* block = static_cast<size_t*>(p) - 2;
  g_held -= *block;
  std::free(block);
}

}  // namespace

void* operator new(const size_t bytes) {
  void* p = take(bytes);
  if (p == nullptr) std::abort();
  return p;
}
void* operator new[](const size_t bytes) { return operator new(bytes); }
void* operator new(const size_t bytes, const std::nothrow_t&) noexcept { return take(bytes); }
void* operator new[](const size_t bytes, const std::nothrow_t&) noexcept { return take(bytes); }
void operator delete(void* p) noexcept { give(p); }
void operator delete[](void* p) noexcept { give(p); }
void operator delete(void* p, size_t) noexcept { give(p); }
void operator delete[](void* p, size_t) noexcept { give(p); }

namespace {

// The longest value an attribute reaches the chapter parser with (SaxParserYxml.cpp, kAttrValueLen).
constexpr size_t kLongestAttribute = 383;

// A run's style as a PDF conversion writes it, no two the same, padded to `length`.
std::string runStyle(const int i, const size_t length = 0) {
  std::string text = "left:" + std::to_string(100 + i % 800) + "px;top:" + std::to_string(100 + i / 800) + "px;";
  if (text.size() < length) text.append(length - text.size(), ' ');
  return text;
}

CssStyle weighing(const CssFontWeight weight) {
  CssStyle style;
  style.fontWeight = weight;
  return style;
}

}  // namespace

TEST(StyleMemo, GivesBackWhatItKept) {
  StyleMemo memo;
  EXPECT_EQ(nullptr, memo.find(StyleMemo::keyOf("p", "note")));
  ASSERT_TRUE(memo.keep(StyleMemo::keyOf("p", "note"), weighing(CssFontWeight::Bold)));
  ASSERT_TRUE(memo.keep(StyleMemo::keyOf("font-weight:normal"), weighing(CssFontWeight::Normal)));

  const CssStyle* note = memo.find(StyleMemo::keyOf("p", "note"));
  ASSERT_NE(nullptr, note);
  EXPECT_EQ(CssFontWeight::Bold, note->fontWeight);
  const CssStyle* normal = memo.find(StyleMemo::keyOf("font-weight:normal"));
  ASSERT_NE(nullptr, normal);
  EXPECT_EQ(CssFontWeight::Normal, normal->fontWeight);
  EXPECT_EQ(nullptr, memo.find(StyleMemo::keyOf("p", "notes")));
  EXPECT_EQ(nullptr, memo.find(StyleMemo::keyOf("p", "")));
  EXPECT_EQ(nullptr, memo.find(StyleMemo::keyOf("", "note")));
}

// A tag and its class are one key, however they are handed over, and the bar between them counts.
TEST(StyleMemo, ATagAndItsClassAreOneKey) {
  EXPECT_EQ(StyleMemo::keyOf("span|c1 c2"), StyleMemo::keyOf("span", "c1 c2"));
  EXPECT_EQ(StyleMemo::keyOf("span|"), StyleMemo::keyOf("span", ""));
  EXPECT_FALSE(StyleMemo::keyOf("spanc1") == StyleMemo::keyOf("span", "c1"));
}

// 400,000 runs of a PDF, whose styles differ in a few digits and are all of one length: 32 bits would give about 20
// pairs of them one key.
TEST(StyleMemo, LikeTextsOfOneLengthHaveKeysOfTheirOwn) {
  std::unordered_set<uint64_t> seen;
  constexpr int kRuns = 400000;
  seen.reserve(kRuns);
  for (int i = 0; i < kRuns; ++i) seen.insert(StyleMemo::keyOf(runStyle(i)).hash);
  EXPECT_EQ(static_cast<size_t>(kRuns), seen.size());
}

// Full, with the longest styles there are, it holds the styles and a key each: none of the texts.
TEST(StyleMemo, HoldsNoneOfTheTexts) {
  const size_t before = g_held;
  {
    StyleMemo memo;
    for (int i = 0; i < static_cast<int>(StyleMemo::kMaxEntries); ++i) {
      ASSERT_TRUE(memo.keep(StyleMemo::keyOf(runStyle(i, kLongestAttribute)), CssStyle{})) << i;
    }
    EXPECT_LE(g_held - before, StyleMemo::kMaxEntries * (sizeof(CssStyle) + 24));
    for (int i = 0; i < static_cast<int>(StyleMemo::kMaxEntries); ++i) {
      EXPECT_NE(nullptr, memo.find(StyleMemo::keyOf(runStyle(i, kLongestAttribute)))) << i;
    }
  }
  EXPECT_EQ(before, g_held);
}

TEST(StyleMemo, TakesNoMoreThanItsLimit) {
  StyleMemo memo;
  for (int i = 0; i < static_cast<int>(StyleMemo::kMaxEntries); ++i) {
    ASSERT_TRUE(memo.keep(StyleMemo::keyOf(runStyle(i)), CssStyle{})) << i;
  }
  const size_t held = g_held;
  EXPECT_FALSE(memo.keep(StyleMemo::keyOf("one more"), CssStyle{}));
  EXPECT_EQ(nullptr, memo.find(StyleMemo::keyOf("one more")));
  EXPECT_EQ(held, g_held);
}

// No block for it: the style is not kept, and what was is still there.
TEST(StyleMemo, GoesWithoutWhereTheHeapHasNoBlock) {
  // Their keys first: the texts need the heap themselves.
  StyleMemo::Key keys[StyleMemo::kMaxEntries];
  for (size_t i = 0; i < StyleMemo::kMaxEntries; ++i) keys[i] = StyleMemo::keyOf(runStyle(static_cast<int>(i)));

  StyleMemo memo;
  g_refuse = true;
  const bool keptWithout = memo.keep(keys[0], CssStyle{});
  g_refuse = false;
  EXPECT_FALSE(keptWithout);
  EXPECT_EQ(nullptr, memo.find(keys[0]));

  ASSERT_TRUE(memo.keep(keys[0], CssStyle{}));
  g_refuse = true;
  size_t kept = 1;
  while (kept < StyleMemo::kMaxEntries && memo.keep(keys[kept], CssStyle{})) ++kept;
  g_refuse = false;
  EXPECT_LT(kept, StyleMemo::kMaxEntries);
  for (size_t i = 0; i < kept; ++i) EXPECT_NE(nullptr, memo.find(keys[i])) << i;
  EXPECT_TRUE(memo.keep(keys[kept], CssStyle{}));
}
