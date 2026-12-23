#include "TxtHeading.h"

#include <ArabicScripts.h>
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

bool isDigit(const uint32_t cp) { return cp >= '0' && cp <= '9'; }

template <size_t N>
bool isOneOf(const char32_t (&set)[N], const uint32_t cp) {
  return std::find(std::begin(set), std::end(set) - 1, static_cast<char32_t>(cp)) != std::end(set) - 1;
}

bool isNumeral(const uint32_t cp) {
  return isDigit(cp) || (cp >= 0xFF10 && cp <= 0xFF19) ||
         isOneOf(U"零〇○一二三四五六七八九十百千万萬两兩廿卅壹贰貳叁參肆伍陆陸柒捌玖拾", cp);
}

// 第 number unit. None when `cp` is no unit.
TxtLevel unitLevel(const uint32_t cp) {
  if (cp == U'部') return TxtLevel::Part;
  if (isOneOf(U"卷集篇", cp)) return TxtLevel::Volume;
  if (isOneOf(U"節节", cp)) return TxtLevel::Section;
  return isOneOf(U"章回話话幕折則则", cp) ? TxtLevel::Chapter : TxtLevel::None;
}

TxtLevel numberedCjk(Cursor c) {
  if (c.take() != U'第') return TxtLevel::None;
  int numerals = 0;
  while (true) {
    c.skip(txtIsBlank);
    const int run = c.skip(isNumeral);
    if (run == 0) break;
    numerals += run;
  }
  if (numerals == 0) return TxtLevel::None;
  const uint32_t unit = c.take();
  const TxtLevel level = unitLevel(unit);
  // 第三回合 and 第二部分 are words. 章 begins none, and many files write 第12章空屋 without a space.
  if (level == TxtLevel::None || unit == U'章' || c.done()) return level;
  return txtIsBlank(c.peek()) || isOneOf(U"：:．.-–—、（(【《「『“\"", c.peek()) ? level : TxtLevel::None;
}

TxtLevel unnumbered(const std::string_view line) {
  static constexpr std::string_view kWords[] = {"序章", "序幕",   "序言", "序",       "楔子",     "引子",
                                                "前言", "尾聲",   "尾声", "後記",     "后记",     "終章",
                                                "终章", "番外篇", "番外", "Prologue", "Epilogue", "Preface"};
  return std::any_of(std::begin(kWords), std::end(kWords),
                     [line](const std::string_view word) {
                       Cursor c(line);
                       if (!c.skipWord(word)) return false;
                       return c.done() || txtIsBlank(c.peek()) || isNumeral(c.peek()) || isOneOf(U":：(（", c.peek());
                     })
             ? TxtLevel::Chapter
             : TxtLevel::None;
}

// Steps over a Roman numeral as one is written, in letters of one case: "Mild" and "Did" are none, for all their
// letters. False when there is none.
bool skipRoman(Cursor& c) {
  const bool upper = c.peek() < 'a';
  const auto letter = [upper](const char wanted) {
    return [upper, wanted](const uint32_t cp) { return cp == static_cast<uint32_t>(upper ? wanted - 32 : wanted); };
  };
  const size_t begin = c.at();
  if (c.skip(letter('m')) > 3) return false;
  // Hundreds, tens and ones are written alike.
  static constexpr struct {
    char one, five, ten;
  } kPlaces[] = {{'c', 'd', 'm'}, {'x', 'l', 'c'}, {'i', 'v', 'x'}};
  for (const auto& place : kPlaces) {
    const int before = c.skip(letter(place.one));
    if (before > 3) return false;
    if (before == 1 && (letter(place.five)(c.peek()) || letter(place.ten)(c.peek()))) {  // IV, IX
      c.take();
    } else if (before == 0 && letter(place.five)(c.peek())) {
      c.take();
      if (c.skip(letter(place.one)) > 3) return false;
    }
  }
  return c.at() != begin;
}

TxtLevel numberedEnglish(const std::string_view line) {
  struct Word {
    std::string_view text;
    TxtLevel level;
  };
  static constexpr Word kWords[] = {{"chapter", TxtLevel::Chapter}, {"part", TxtLevel::Part}, {"book", TxtLevel::Book}};
  // Of a letter: punctuation has no case. Past ASCII every other codepoint of a narrow script counts as one.
  const auto isLower = [](const uint32_t cp) {
    if (cp < 0x80) return cp >= 'a' && cp <= 'z';
    return cp >= 0xC0 && !(cp >= 0x2000 && cp <= 0x206F) && utf8LowerCodepoint(cp) == cp && txtColumns(cp) == 1;
  };
  for (const Word& word : kWords) {
    Cursor c(line);
    if (!c.skipWord(word.text)) continue;
    if (c.skip(txtIsBlank) == 0) return TxtLevel::None;
    if (c.skip(isDigit) == 0 && !skipRoman(c)) return TxtLevel::None;
    if (c.done() || isOneOf(U":：]", c.peek())) return word.level;
    // "Chapter 1 was the longest" goes on in lower case, and so does "part I—though I say it"; a title does not.
    if (c.skip([](const uint32_t cp) { return isOneOf(U".-–—", cp); }) == 0 && !txtIsBlank(c.peek())) {
      return TxtLevel::None;
    }
    c.skip(txtIsBlank);
    return c.done() || !isLower(c.peek()) ? word.level : TxtLevel::None;
  }
  return TxtLevel::None;
}

TxtLevel numberedKorean(Cursor c) {
  const auto isAsciiSpace = [](const uint32_t cp) { return cp == ' '; };
  if (c.take() != U'제') return TxtLevel::None;
  c.skip(isAsciiSpace);
  if (c.skip(isDigit) == 0) return TxtLevel::None;
  c.skip(isAsciiSpace);
  if (!isOneOf(U"장화", c.take())) return TxtLevel::None;
  return c.done() || isOneOf(U" .:", c.peek()) ? TxtLevel::Chapter : TxtLevel::None;
}

// Whether a heading can begin with `cp`, which spares almost every line of a book the rest: 第 and 제, and the first
// characters of the words above.
bool mayBegin(const uint32_t cp) { return isOneOf(U"第제序楔引前尾後后終终番bBcCpPeE", cp); }

// The marks over and under a letter, which take no column: the combining accents, and the vowels of Hebrew and Arabic.
bool isVowelMark(const uint32_t cp) {
  if (cp < 0x0300) return false;
  return cp <= 0x036F || (cp >= 0x0591 && cp <= 0x05BD) || cp == 0x05BF || cp == 0x05C1 || cp == 0x05C2 ||
         cp == 0x05C4 || cp == 0x05C5 || cp == 0x05C7 || arabic::isMark(cp);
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
  if (cp < kWide[0].first) return isVowelMark(cp) ? 0 : 1;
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
  if (!mayBegin(c.peek())) return {};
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
  TxtLevel level = numberedCjk(Cursor(title));
  if (level == TxtLevel::None) level = unnumbered(title);
  if (level == TxtLevel::None) level = numberedEnglish(title);
  if (level == TxtLevel::None) level = numberedKorean(Cursor(title));
  return level == TxtLevel::None ? TxtHeading{} : TxtHeading{title, level};
}

size_t txtTitle(const std::string_view title, char* out) {
  size_t length = 0;
  for (Cursor c(title); !c.done();) {
    const uint32_t cp = c.take();
    if (!txtIsBlank(cp)) {
      length += txtEncode(cp, out + length);
    } else if (length != 0 && out[length - 1] != ' ') {
      out[length++] = ' ';
    }
  }
  return length;
}
