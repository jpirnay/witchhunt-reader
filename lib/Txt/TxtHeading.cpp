#include "TxtHeading.h"

#include <Utf8.h>

#include <algorithm>
#include <iterator>

namespace {

// A walk over the codepoints of a string_view, which has no terminator for utf8NextCodepoint() to stop at.
class Cursor {
 public:
  explicit Cursor(const std::string_view text) : text_(text) {}

  [[nodiscard]] bool done() const { return at_ >= text_.size(); }
  [[nodiscard]] size_t at() const { return at_; }

  // 0 at the end.
  [[nodiscard]] uint32_t peek() const {
    size_t next = at_;
    return read(next);
  }
  uint32_t take() { return read(at_); }

  template <typename Test>
  int skip(Test&& test) {
    int skipped = 0;
    while (!done() && test(peek())) {
      take();
      skipped++;
    }
    return skipped;
  }

  // Steps over `word` when the text goes on with it. ASCII letters match in either case.
  bool skipWord(const std::string_view word) {
    if (text_.size() - at_ < word.size()) return false;
    for (size_t i = 0; i < word.size(); ++i) {
      if (lower(text_[at_ + i]) != lower(word[i])) return false;
    }
    at_ += word.size();
    return true;
  }

 private:
  static char lower(const char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c; }

  uint32_t read(size_t& at) const {
    if (at >= text_.size()) return 0;
    const auto* start = reinterpret_cast<const unsigned char*>(text_.data()) + at;
    if (static_cast<size_t>(utf8CodepointLen(*start)) > text_.size() - at) {
      at++;
      return REPLACEMENT_GLYPH;
    }
    const unsigned char* next = start;
    const uint32_t cp = utf8NextCodepoint(&next);
    at += std::max<size_t>(1, static_cast<size_t>(next - start));
    return cp;
  }

  std::string_view text_;
  size_t at_ = 0;
};

bool isSpace(const uint32_t cp) { return cp == ' ' || cp == '\t' || cp == 0x3000; }
bool isPlainSpace(const uint32_t cp) { return cp == ' ' || cp == '\t'; }
bool isDigit(const uint32_t cp) { return cp >= '0' && cp <= '9'; }

template <size_t N>
bool isOneOf(const char32_t (&set)[N], const uint32_t cp) {
  return std::find(std::begin(set), std::end(set) - 1, static_cast<char32_t>(cp)) != std::end(set) - 1;
}

bool isNumeral(const uint32_t cp) {
  return isDigit(cp) || (cp >= 0xFF10 && cp <= 0xFF19) ||
         isOneOf(U"零〇○一二三四五六七八九十百千万萬两兩廿卅壹贰貳叁參肆伍陆陸柒捌玖拾", cp);
}

// 第 number unit. 0 when `cp` is no unit.
uint8_t unitLevel(const uint32_t cp) {
  if (cp == U'部') return 3;
  if (isOneOf(U"卷集篇", cp)) return 2;
  return isOneOf(U"章節节回話话幕折則则", cp) ? 1 : 0;
}

uint8_t numberedCjk(Cursor c) {
  if (c.take() != U'第') return 0;
  int numerals = 0;
  while (true) {
    c.skip(isSpace);
    const int run = c.skip(isNumeral);
    if (run == 0) break;
    numerals += run;
  }
  if (numerals == 0) return 0;
  const uint32_t unit = c.take();
  const uint8_t level = unitLevel(unit);
  // 第三回合 and 第二部分 are words. 章 begins none, and many files write 第12章空屋 without a space.
  if (level == 0 || unit == U'章' || c.done()) return level;
  return isSpace(c.peek()) || isOneOf(U"：:．.-–—、（(【《「『“\"", c.peek()) ? level : 0;
}

uint8_t unnumbered(const std::string_view line) {
  static constexpr std::string_view kWords[] = {"序章", "序幕", "序言",     "序",       "楔子",   "引子",
                                                "前言", "尾聲", "尾声",     "後記",     "后记",   "終章",
                                                "终章", "番外", "Prologue", "Epilogue", "Preface"};
  return std::any_of(std::begin(kWords), std::end(kWords),
                     [line](const std::string_view word) {
                       Cursor c(line);
                       if (!c.skipWord(word)) return false;
                       return c.done() || isSpace(c.peek()) || isNumeral(c.peek()) || isOneOf(U":：(（", c.peek());
                     })
             ? 1
             : 0;
}

uint8_t numberedEnglish(const std::string_view line) {
  struct Word {
    std::string_view text;
    uint8_t level;
  };
  static constexpr Word kWords[] = {{"chapter", 1}, {"book", 3}, {"part", 3}};
  for (const Word& word : kWords) {
    Cursor c(line);
    if (!c.skipWord(word.text)) continue;
    if (c.skip(isPlainSpace) == 0) return 0;
    const auto isRoman = [](const uint32_t cp) { return isOneOf(U"ivxlcdmIVXLCDM", cp); };
    if (c.skip(isDigit) == 0 && c.skip(isRoman) == 0) return 0;
    if (c.done() || isOneOf(U".:-–—：]", c.peek())) return word.level;
    // "Chapter 1 was the longest" goes on in lower case; a title does not.
    if (c.skip(isPlainSpace) == 0) return 0;
    const uint32_t next = c.peek();
    const bool title =
        isDigit(next) || isOneOf(U"\"'“‘(-–—:", next) || utf8LowerCodepoint(next) != next || txtColumns(next) == 2;
    return title ? word.level : 0;
  }
  return 0;
}

uint8_t numberedKorean(Cursor c) {
  const auto isAsciiSpace = [](const uint32_t cp) { return cp == ' '; };
  if (c.take() != U'제') return 0;
  c.skip(isAsciiSpace);
  if (c.skip(isDigit) == 0) return 0;
  c.skip(isAsciiSpace);
  if (!isOneOf(U"장화", c.take())) return 0;
  return c.done() || isOneOf(U" .:", c.peek()) ? 1 : 0;
}

}  // namespace

int txtColumns(const uint32_t cp) {
  struct Range {
    uint32_t first, last;
  };
  // The blocks of East Asian Width W and F that text is written in, from Unicode's EastAsianWidth.txt; an emoji block's
  // few narrow characters count as wide.
  static constexpr Range kWide[] = {{0x1100, 0x115F},   {0x2E80, 0x303E},  {0x3041, 0x4DBF}, {0x4E00, 0xA4CF},
                                    {0xA960, 0xA97F},   {0xAC00, 0xD7A3},  {0xF900, 0xFAFF}, {0xFE10, 0xFE19},
                                    {0xFE30, 0xFE6F},   {0xFF01, 0xFF60},  {0xFFE0, 0xFFE6}, {0x1F300, 0x1F64F},
                                    {0x1F900, 0x1F9FF}, {0x20000, 0x3FFFD}};
  if (cp < kWide[0].first) return 1;
  return std::any_of(std::begin(kWide), std::end(kWide),
                     [cp](const Range& range) { return cp >= range.first && cp <= range.last; })
             ? 2
             : 1;
}

size_t txtEncode(const uint32_t cp, char* out) {
  if (cp < 0x80) {
    out[0] = static_cast<char>(cp);
    return 1;
  }
  const size_t bytes = cp < 0x800 ? 2 : cp < 0x10000 ? 3 : 4;
  static constexpr uint8_t kLead[] = {0, 0, 0xC0, 0xE0, 0xF0};
  uint32_t rest = cp;
  for (size_t i = bytes - 1; i > 0; --i) {
    out[i] = static_cast<char>(0x80 | (rest & 0x3F));
    rest >>= 6;
  }
  out[0] = static_cast<char>(kLead[bytes] | rest);
  return bytes;
}

TxtHeading txtHeading(const std::string_view line) {
  Cursor c(line);
  c.skip(txtIsBlank);
  const size_t begin = c.at();
  size_t end = begin;
  uint32_t last = 0;
  int columns = 0;
  int columnsWithSpace = 0;
  while (!c.done()) {
    const uint32_t cp = c.take();
    columnsWithSpace += txtColumns(cp);
    if (txtIsBlank(cp)) continue;
    end = c.at();
    last = cp;
    columns = columnsWithSpace;
    if (columns > kTxtHeadingMaxColumns) return {};
  }
  // A sentence, or a part of one. Not ？ or ！, which end many a chapter's title.
  if (end == begin || isOneOf(U"。，,；;、", last)) return {};

  const std::string_view title = line.substr(begin, end - begin);
  uint8_t level = numberedCjk(Cursor(title));
  if (level == 0) level = unnumbered(title);
  if (level == 0) level = numberedEnglish(title);
  if (level == 0) level = numberedKorean(Cursor(title));
  return level == 0 ? TxtHeading{} : TxtHeading{title, level};
}
