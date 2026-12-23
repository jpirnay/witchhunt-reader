#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

// Chapter headings of a plain text file: 第十二章, Chapter 4, 序章, 제3화. The idea and the first tables are crossmux's
// TxtChapterIndex.cpp (0x1abin, MIT; as of 0ab0af23), which goes by the start of the line alone; the units, the
// unnumbered headings, Korean, and what is refused are ours.
struct TxtHeading {
  std::string_view title;  // the line without the space around it; empty when the line is no heading
  uint8_t level = 0;       // 3 for a part or a book, 2 for a volume, 1 for a chapter; 0 when the line is no heading
};

// A line wider than this is running text, whatever it starts with. In columns, two for an East Asian wide character.
constexpr int kTxtHeadingMaxColumns = 80;

// `line` is valid UTF-8 without its line end.
TxtHeading txtHeading(std::string_view line);

// Space at the ends of a line: a space, a tab, a carriage return, U+3000, and a byte order mark.
constexpr bool txtIsBlank(const uint32_t cp) {
  return cp == ' ' || cp == '\t' || cp == '\r' || cp == '\n' || cp == 0x3000 || cp == 0xFEFF;
}

// 2 for a character of East Asian Width W or F, else 1.
int txtColumns(uint32_t cp);

// Writes `cp` (valid) as UTF-8 to `out`, which holds four bytes; returns how many it took.
size_t txtEncode(uint32_t cp, char* out);
