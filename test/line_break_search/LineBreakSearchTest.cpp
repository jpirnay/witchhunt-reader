// LineBreakSearch::lineEnd() against the backward search the TXT and Markdown readers ran before it: the same break
// for every line, at a fraction of the measurements.
#include <gtest/gtest.h>

#include <cstdint>
#include <functional>
#include <iterator>
#include <random>
#include <string>
#include <vector>

#include "LineBreakSearch.h"

namespace {

// The readers' former search (TxtReaderActivity's parseAndWrapLines with minSpace 0, MdReaderActivity's span
// break with minSpace = the span's leading spaces), behind the "whole text fits" check both made first.
size_t backwardLineEnd(const std::string& text, const size_t minSpace, const std::function<bool(size_t)>& fits) {
  if (fits(text.size())) return text.size();
  size_t breakPos = text.size();
  while (breakPos > 0 && !fits(breakPos)) {
    const size_t spacePos = text.rfind(' ', breakPos - 1);
    if (spacePos != std::string::npos && spacePos > minSpace) {
      breakPos = spacePos;
    } else {
      breakPos--;
      while (breakPos > 0 && (static_cast<unsigned char>(text[breakPos]) & 0xC0) == 0x80) breakPos--;
    }
  }
  return breakPos;
}

// A width per character, as a font's advances: Latin letters of several widths, spaces, a two-byte and a
// three-byte character. A prefix is the sum of its characters, so a longer prefix is never narrower.
struct Font {
  int widthOf(const std::string& text, const size_t n) const {
    int width = 0;
    for (size_t i = 0; i < n;) {
      const auto c = static_cast<unsigned char>(text[i]);
      if (c == ' ') {
        width += 4;
        i += 1;
      } else if (c < 0x80) {
        width += 5 + (c % 8);
        i += 1;
      } else if (c < 0xE0) {
        width += 9;
        i += 2;
      } else {
        width += 16;
        i += 3;
      }
    }
    return width;
  }
};

std::string randomText(std::mt19937& rng, const size_t chars, const bool leadingSpaces) {
  static const char* const kPieces[] = {"a", "b", "m", "w", "i", "e", "x", " ", " ", "\xC3\xA9", "\xE4\xB8\xAD"};
  std::uniform_int_distribution<size_t> pick(0, std::size(kPieces) - 1);
  std::string text = leadingSpaces ? std::string(rng() % 5, ' ') : std::string();
  for (size_t i = 0; i < chars; i++) text += kPieces[pick(rng)];
  return text;
}

}  // namespace

TEST(LineBreakSearch, FindsTheBreakTheBackwardSearchFound) {
  std::mt19937 rng(20261201);
  const Font font;
  for (int trial = 0; trial < 20000; trial++) {
    const bool leading = trial % 3 == 0;
    const std::string text = randomText(rng, 1 + rng() % 120, leading);
    const int available = static_cast<int>(rng() % 400);
    const size_t minSpace = leading ? text.find_first_not_of(' ') : (trial % 7 == 0 ? std::string::npos : 0);
    const auto fits = [&](const size_t n) { return font.widthOf(text, n) <= available; };
    ASSERT_EQ(LineBreakSearch::lineEnd(text, minSpace, fits), backwardLineEnd(text, minSpace, fits))
        << "text \"" << text << "\" available " << available << " minSpace " << minSpace;
  }
}

TEST(LineBreakSearch, MeasuresAboutOneLineNotTheParagraph) {
  // A paragraph of the TXT test file that took over a minute to index on the X3: 280 characters, a line ~40.
  std::string paragraph = "Paragraph 7.";
  for (int i = 0; i < 6; i++) paragraph += " The quick brown fox jumps over the lazy dog.";
  const Font font;
  const int available = font.widthOf("Paragraph 7. The quick brown fox jumps", 38);
  size_t forward = 0;
  size_t backward = 0;
  const size_t forwardEnd = LineBreakSearch::lineEnd(paragraph, 0, [&](const size_t n) {
    ++forward;
    return font.widthOf(paragraph, n) <= available;
  });
  const size_t backwardEnd = backwardLineEnd(paragraph, 0, [&](const size_t n) {
    ++backward;
    return font.widthOf(paragraph, n) <= available;
  });
  EXPECT_EQ(forwardEnd, backwardEnd);
  EXPECT_LE(forward, 9u) << "one measurement per word on the line, plus the whole text and the first that overflows";
  EXPECT_GT(backward, 40u) << "the backward search measured every word end down to the fit";
}

TEST(LineBreakSearch, NothingFitsMeansZero) {
  const Font font;
  const std::string text = "\xE4\xB8\xAD\xE4\xB8\xAD";
  EXPECT_EQ(LineBreakSearch::lineEnd(text, 0, [&](const size_t n) { return font.widthOf(text, n) <= 10; }), 0u);
}

TEST(LineBreakSearch, ASpanOfSpacesOnlyBreaksBetweenCharacters) {
  // minSpace npos (find_first_not_of on spaces only) leaves no space to break at, and must not wrap to 0.
  const std::string text(10, ' ');
  EXPECT_EQ(LineBreakSearch::lineEnd(text, std::string::npos, [](const size_t n) { return n <= 4; }), 4u);
}
