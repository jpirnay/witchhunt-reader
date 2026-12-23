#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "TxtUtf8.h"

// Chapter headings of a plain text file: 第十二章, Chapter 4, 序章, 제3화. The idea and the first tables are crossmux's
// TxtChapterIndex.cpp (0x1abin, MIT; as of 0ab0af23), which goes by the start of the line alone; the units, the
// unnumbered headings, Korean, and what is refused are ours.

// What a heading heads, the wider the higher. The TOC's own levels go the other way: there 1 is the top
// (BookMetadataCache::createTocEntry).
enum class TxtLevel : uint8_t {
  None,     // no heading
  Section,  // 節
  Chapter,  // 章, Chapter, 序章
  Volume,   // 卷, 集, 篇
  Part,     // 部, Part
  Book,     // Book
};

struct TxtHeading {
  std::string_view title;  // the line without the space around it; empty when the line is no heading
  TxtLevel level = TxtLevel::None;
};

// A line wider than this is running text, whatever it starts with. In columns, two for an East Asian wide character.
constexpr int kTxtHeadingMaxColumns = 80;

// `line` is valid UTF-8 without its line end.
TxtHeading txtHeading(std::string_view line);

// Space: a space, a tab, a line end, U+3000, a no-break space, the spaces of a width (U+2000 to U+200A), and a byte
// order mark.
constexpr bool txtIsBlank(const uint32_t cp) {
  return cp == ' ' || cp == '\t' || cp == '\r' || cp == '\n' || cp == 0x3000 || cp == 0xA0 ||
         (cp >= 0x2000 && cp <= 0x200A) || cp == 0xFEFF;
}

// What a character of the file, as TxtUtf8 hands it out, is in the book: a control character is a space, but for the
// tab, and what is not UTF-8 or no character is U+FFFD. A NUL is left out before this is asked.
constexpr uint32_t txtShown(const uint32_t cp) {
  if (cp < 0x20 && cp != '\t') return ' ';
  return cp == TxtUtf8::kBad || cp == 0xFFFE || cp == 0xFFFF ? 0xFFFD : cp;
}

// 2 for a character of East Asian Width W or F, 0 for a mark over or under a letter, else 1.
int txtColumns(uint32_t cp);

// Writes `cp` (valid) as UTF-8 to `out`, which holds four bytes; returns how many it took.
size_t txtEncode(uint32_t cp, char* out);

// Writes a heading's title as the book shows it to `out`, which holds title.size() bytes: space inside it, which files
// type by the handful to set a chapter's name off from its number, is one space. Returns the length.
size_t txtTitle(std::string_view title, char* out);
