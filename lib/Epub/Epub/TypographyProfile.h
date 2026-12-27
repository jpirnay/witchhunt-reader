#pragma once

#include <cstdint>
#include <string>

#include "VerticalOrientation.h"

class LanguageHyphenator;

// The marks a language sets around a quotation (<q>), and around one inside it. UTF-8, with the no-break space French
// has inside them.
struct QuotationMarks {
  const char* open;
  const char* close;
  const char* innerOpen;
  const char* innerClose;
};
// English, and every language without a row of its own (TypographyProfile.cpp).
inline constexpr QuotationMarks kEnglishQuotationMarks = {"\xE2\x80\x9C", "\xE2\x80\x9D", "\xE2\x80\x98",
                                                          "\xE2\x80\x99"};

// How a language's text is laid out, chosen once per section build from the book's language tag (OPF
// dc:language). Layout asks the profile instead of testing for "a CJK book" in several places, so a language
// added or corrected is one entry in TypographyProfile.cpp.
//
// Rules that follow from the characters alone stay with the characters: CJK line breaking and kinsoku
// (CjkLineBreak.h) and the Simplified Chinese punctuation widths on CJK punctuation apply in every book. The
// profile decides what needs the language.
// Section numbers ("spec 5.4") refer to docs/design/cjk-typography.md.
struct TypographyProfile {
  // Where lines may break. Informational in this round: CjkLineBreak applies its rules by character.
  enum class Breaking : uint8_t { AtSpaces, BetweenCharacters, KoreanWords };
  // What a justified line stretches. Informational in this round, as Breaking.
  enum class Justify : uint8_t { WordSpaces, BetweenCharacters };
  // The punctuation width table (CjkPunctuation.h).
  enum class Punctuation : uint8_t { SimplifiedChinese, TraditionalChinese, Japanese };
  // Which way characters run inside a line: the book's language decides (Hebrew, Arabic, Persian, Urdu, Yiddish run
  // RightToLeft). A paragraph with no letter of its own, and no dir, takes this.
  enum class Direction : uint8_t { LeftToRight, RightToLeft };

  Breaking breaking = Breaking::AtSpaces;
  Justify justify = Justify::WordSpaces;
  Punctuation punctuation = Punctuation::SimplifiedChinese;
  // How its punctuation is set down a column (VerticalOrientation.h): the two Chinese styles keep ：； upright, and
  // Traditional Chinese centres its marks. Korean keeps Standard: its table above is only the default.
  ColumnMarks columnMarks = ColumnMarks::Standard;
  // Chinese whose tag names neither a script nor a region (a bare "zh"): set across a line as Simplified Chinese, and
  // down a column as Traditional Chinese (forColumns), the style vertical Chinese books are mostly printed in (#1209).
  bool untaggedChinese = false;
  // A quarter em between Han or kana and a Latin letter or digit with no space between them (spec 5.4).
  bool cjkLatinGap = false;
  // Text width and first-line indent rounded down to whole ems, so CJK characters sit in columns.
  bool wholeEmGrid = false;
  // The first-line indent, in ems, of a body paragraph whose book sets none (ParagraphIndent.h): two in Chinese.
  uint8_t defaultIndentEms = 1;
  Direction direction = Direction::LeftToRight;
  // A book may set this language vertically (CSS writing-mode); FlowContext::requestFor reads it.
  bool verticalAllowed = false;
  // The language is written with the CJK repertoire (Chinese, Japanese, Korean): thousands of Han characters, kana or
  // Hangul syllables rather than an alphabet's hundred-odd letters, whatever its line breaking (Korean breaks at
  // spaces). Not a layout rule: the reader asks it what a chapter's glyphs cost a font drawn on demand
  // (InPlaceBuildGate.h).
  bool cjkRepertoire = false;
  // The language writes i and ı as two letters, whose capitals are İ and I (Turkish, Azerbaijani).
  bool dottedI = false;
  // The language is written in a script the shaper shapes (the ten Indic scripts, Arabic and Myanmar). Not a layout
  // rule: the reader asks it whether a chapter's build shapes on the heap (InPlaceBuildGate.h).
  bool shapedScript = false;
  const QuotationMarks* quotationMarks = &kEnglishQuotationMarks;
  // The language's hyphenation patterns, null when it has none.
  const LanguageHyphenator* hyphenator = nullptr;
  // ot::languageTagsFor(the tag): the OpenType language systems a shaped word tries; null: the script's default.
  const uint32_t* shapingLanguage = nullptr;

  // The profile for a BCP 47 tag ("ja", "zh-Hant-TW", "zh_CN", "en-US"); Latin rules for an empty or unknown
  // one. Case and '-'/'_' do not matter.
  static TypographyProfile forLanguage(const std::string& tag);

  // The profile a vertical section sets its text with: an untagged Chinese book's takes the Traditional Chinese
  // punctuation table and centred marks; any other is this one.
  TypographyProfile forColumns() const;
};
