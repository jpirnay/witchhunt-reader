#include "ScriptCount.h"

#include <MyanmarScript.h>
#include <Utf8.h>

#include <algorithm>
#include <iterator>
#include <tuple>

#include "TraditionalHan.h"

namespace {

// Common characters only one of the two scripts writes, in codepoint order.
constexpr char16_t kTraditional[] = u"來個們問國對從時書會東為無當發經聞見話語說讀車這進過還長門開間關馬";
constexpr char16_t kSimplified[] = u"东个为书从们会关发国对开当无时来经见话语说读车过还这进长门问间闻马";
static_assert(std::size(kTraditional) == std::size(kSimplified));
static_assert(std::is_sorted(std::begin(kTraditional), std::end(kTraditional) - 1));
static_assert(std::is_sorted(std::begin(kSimplified), std::end(kSimplified) - 1));

template <size_t N>
bool isIn(const char16_t (&sorted)[N], const uint32_t cp) {
  return cp <= 0xFFFF && std::binary_search(std::begin(sorted), std::end(sorted) - 1, static_cast<char16_t>(cp));
}

bool isTraditionalOnly(const uint32_t cp) {
  const uint32_t bit = cp - traditional_han::kFirst;  // one before kFirst is far past the end
  return bit / 32 < std::size(traditional_han::kBits) && (traditional_han::kBits[bit / 32] >> (bit % 32) & 1) != 0;
}

bool isHan(const uint32_t cp) {
  return (cp >= 0x4E00 && cp <= 0x9FFF) || (cp >= 0x3400 && cp <= 0x4DBF) || (cp >= 0xF900 && cp <= 0xFAFF) ||
         (cp >= 0x20000 && cp <= 0x3FFFD);
}

// The other scripts whose books need a language: their fonts are packs of their own, and Hebrew and Arabic run from
// right to left. A script tells the language only where one language has it, or nearly: Devanagari is taken for Hindi,
// and Arabic, which Persian and Urdu write too, for no language (its row takes in Syriac, Thaana and N'Ko, which run
// the same way). LanguageTag.h knows every tag (TxtScanTest).
struct Script {
  uint32_t first, last;
  const char* language;
};
constexpr Script kScripts[] = {{0x0590, 0x05FF, "he"}, {0x0600, 0x08FF, "und-Arab"}, {0x0900, 0x097F, "hi"},
                               {0x0980, 0x09FF, "bn"}, {0x0A00, 0x0A7F, "pa"},       {0x0A80, 0x0AFF, "gu"},
                               {0x0B00, 0x0B7F, "or"}, {0x0B80, 0x0BFF, "ta"},       {0x0C00, 0x0C7F, "te"},
                               {0x0C80, 0x0CFF, "kn"}, {0x0D00, 0x0D7F, "ml"},       {0x0D80, 0x0DFF, "si"},
                               {0x1000, 0x109F, "my"}};

// The index in kScripts, or its size.
size_t scriptOf(const uint32_t cp) {
  if (cp < kScripts[0].first || cp > std::end(kScripts)[-1].last) return std::size(kScripts);
  return static_cast<size_t>(
      std::find_if(std::begin(kScripts), std::end(kScripts),
                   [cp](const Script& script) { return cp >= script.first && cp <= script.last; }) -
      std::begin(kScripts));
}

// Letters of the scripts that are not Han, kana or Hangul, near enough to weigh them against those.
bool isOtherLetter(const uint32_t cp) {
  if (cp < 0x80) return (cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z');
  if (cp == 0x0964 || cp == 0x0965) return false;  // the Indic full stops, which can stand alone
  return cp >= 0xC0 && !(cp >= 0x2000 && cp <= 0x303F) && !(cp >= 0xFE00 && cp <= 0xFFFF);
}

}  // namespace

void ScriptCount::add(const uint32_t cp) {
  static_assert(std::size(kScripts) == std::tuple_size_v<decltype(scriptWords_)>);
  if (cp == 0x200C || cp == 0x200D) return;  // the joiners stand inside a word
  if (isHan(cp)) {
    han_++;
    if (isIn(kTraditional, cp)) traditional_++;
    if (isIn(kSimplified, cp)) simplified_++;
    if (isTraditionalOnly(cp)) traditionalOnly_ = true;
  } else if (utf8IsKana(cp)) {
    kana_++;
  } else if (utf8IsHangul(cp)) {
    hangul_++;
  }
  const bool inWord = isOtherLetter(cp) && !utf8IsHangul(cp) && !utf8IsKana(cp) && !isHan(cp);
  // Burmese has no space between its words, so there a consonant weighs as much as a word.
  if (inWord && (!inOtherWord_ || myanmar::isConsonant(cp))) {
    otherWords_++;
    if (const size_t script = scriptOf(cp); script < scriptWords_.size()) scriptWords_[script]++;
  }
  inOtherWord_ = inWord;
}

const char* ScriptCount::language() const {
  const uint32_t cjk = han_ + kana_ + hangul_;
  const auto script = std::max_element(scriptWords_.begin(), scriptWords_.end());
  const uint32_t most = std::max(cjk, *script);
  if (most == 0 || uint64_t{most} * 10 < uint64_t{cjk + otherWords_} * 3) return "";
  if (*script > cjk) return kScripts[script - scriptWords_.begin()].language;
  if (hangul_ * 2 >= cjk) return "ko";
  if (kana_ * 20 >= han_ + kana_) return "ja";
  if (traditional_ != simplified_) return traditional_ > simplified_ ? "zh-Hant" : "zh-Hans";
  // A poem can do without all of those. One other character that Simplified Chinese does not write settles it: a font
  // for that has no glyph for it. Without one the text is written alike in both, or Simplified, which "zh" is set as.
  return traditionalOnly_ ? "zh-Hant" : "zh";
}
