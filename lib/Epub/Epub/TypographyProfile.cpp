#include "TypographyProfile.h"

#include <OtShaper.h>

#include "LanguageTag.h"
#include "hyphenation/Hyphenator.h"

namespace {

// From Unicode CLDR's delimiters; French with the space its typography has there. A row for a region or a script
// comes before its language's.
struct QuotationRow {
  const char* tag;
  QuotationMarks marks;
};
constexpr QuotationRow kQuotationRows[] = {
    {"cs", {"\xE2\x80\x9E", "\xE2\x80\x9C", "\xE2\x80\x9A", "\xE2\x80\x98"}},                  // „ “, ‚ ‘
    {"de", {"\xE2\x80\x9E", "\xE2\x80\x9C", "\xE2\x80\x9A", "\xE2\x80\x98"}},                  // „ “, ‚ ‘
    {"et", {"\xE2\x80\x9E", "\xE2\x80\x9C", "\xE2\x80\x9A", "\xE2\x80\x98"}},                  // „ “, ‚ ‘
    {"hr", {"\xE2\x80\x9E", "\xE2\x80\x9C", "\xE2\x80\x9A", "\xE2\x80\x98"}},                  // „ “, ‚ ‘
    {"is", {"\xE2\x80\x9E", "\xE2\x80\x9C", "\xE2\x80\x9A", "\xE2\x80\x98"}},                  // „ “, ‚ ‘
    {"mk", {"\xE2\x80\x9E", "\xE2\x80\x9C", "\xE2\x80\x9A", "\xE2\x80\x98"}},                  // „ “, ‚ ‘
    {"sk", {"\xE2\x80\x9E", "\xE2\x80\x9C", "\xE2\x80\x9A", "\xE2\x80\x98"}},                  // „ “, ‚ ‘
    {"sl", {"\xE2\x80\x9E", "\xE2\x80\x9C", "\xE2\x80\x9A", "\xE2\x80\x98"}},                  // „ “, ‚ ‘
    {"bg", {"\xE2\x80\x9E", "\xE2\x80\x9C", "\xE2\x80\x9E", "\xE2\x80\x9C"}},                  // „ “, „ “
    {"lt", {"\xE2\x80\x9E", "\xE2\x80\x9C", "\xE2\x80\x9E", "\xE2\x80\x9C"}},                  // „ “, „ “
    {"ka", {"\xE2\x80\x9E", "\xE2\x80\x9C", "\xC2\xAB", "\xC2\xBB"}},                          // „ “, « »
    {"bs", {"\xE2\x80\x9E", "\xE2\x80\x9D", "\xE2\x80\x98", "\xE2\x80\x99"}},                  // „ ”, ‘ ’
    {"sr", {"\xE2\x80\x9E", "\xE2\x80\x9D", "\xE2\x80\x99", "\xE2\x80\x99"}},                  // „ ”, ’ ’
    {"pl", {"\xE2\x80\x9E", "\xE2\x80\x9D", "\xC2\xAB", "\xC2\xBB"}},                          // „ ”, « »
    {"ro", {"\xE2\x80\x9E", "\xE2\x80\x9D", "\xC2\xAB", "\xC2\xBB"}},                          // „ ”, « »
    {"hu", {"\xE2\x80\x9E", "\xE2\x80\x9D", "\xC2\xBB", "\xC2\xAB"}},                          // „ ”, » «
    {"be", {"\xC2\xAB", "\xC2\xBB", "\xE2\x80\x9E", "\xE2\x80\x9C"}},                          // « », „ “
    {"ru", {"\xC2\xAB", "\xC2\xBB", "\xE2\x80\x9E", "\xE2\x80\x9C"}},                          // « », „ “
    {"uk", {"\xC2\xAB", "\xC2\xBB", "\xE2\x80\x9E", "\xE2\x80\x9C"}},                          // « », „ “
    {"fr-ch", {"\xC2\xAB", "\xC2\xBB", "\xE2\x80\xB9", "\xE2\x80\xBA"}},                       // « », ‹ ›
    {"fa", {"\xC2\xAB", "\xC2\xBB", "\xE2\x80\xB9", "\xE2\x80\xBA"}},                          // « », ‹ ›
    {"pt-pt", {"\xC2\xAB", "\xC2\xBB", "\xE2\x80\x9C", "\xE2\x80\x9D"}},                       // « », “ ”
    {"ca", {"\xC2\xAB", "\xC2\xBB", "\xE2\x80\x9C", "\xE2\x80\x9D"}},                          // « », “ ”
    {"el", {"\xC2\xAB", "\xC2\xBB", "\xE2\x80\x9C", "\xE2\x80\x9D"}},                          // « », “ ”
    {"eu", {"\xC2\xAB", "\xC2\xBB", "\xE2\x80\x9C", "\xE2\x80\x9D"}},                          // « », “ ”
    {"it", {"\xC2\xAB", "\xC2\xBB", "\xE2\x80\x9C", "\xE2\x80\x9D"}},                          // « », “ ”
    {"fr", {"\xC2\xAB\xC2\xA0", "\xC2\xA0\xC2\xBB", "\xC2\xAB\xC2\xA0", "\xC2\xA0\xC2\xBB"}},  // « », « »
    {"hy", {"\xC2\xAB", "\xC2\xBB", "\xC2\xAB", "\xC2\xBB"}},                                  // « », « »
    {"nb", {"\xC2\xAB", "\xC2\xBB", "\xE2\x80\x98", "\xE2\x80\x99"}},                          // « », ‘ ’
    {"nn", {"\xC2\xAB", "\xC2\xBB", "\xE2\x80\x98", "\xE2\x80\x99"}},                          // « », ‘ ’
    {"no", {"\xC2\xAB", "\xC2\xBB", "\xE2\x80\x98", "\xE2\x80\x99"}},                          // « », ‘ ’
    {"nl", {"\xE2\x80\x98", "\xE2\x80\x99", "\xE2\x80\x98", "\xE2\x80\x99"}},                  // ‘ ’, ‘ ’
    {"fi", {"\xE2\x80\x9D", "\xE2\x80\x9D", "\xE2\x80\x99", "\xE2\x80\x99"}},                  // ” ”, ’ ’
    {"sv", {"\xE2\x80\x9D", "\xE2\x80\x9D", "\xE2\x80\x99", "\xE2\x80\x99"}},                  // ” ”, ’ ’
    {"he", {"\xE2\x80\x9D", "\xE2\x80\x9D", "\xE2\x80\x99", "\xE2\x80\x99"}},                  // ” ”, ’ ’
    {"iw", {"\xE2\x80\x9D", "\xE2\x80\x9D", "\xE2\x80\x99", "\xE2\x80\x99"}},                  // ” ”, ’ ’
    {"ar", {"\xE2\x80\x9D", "\xE2\x80\x9C", "\xE2\x80\x99", "\xE2\x80\x98"}},                  // ” “, ’ ‘
    {"ja", {"\xE3\x80\x8C", "\xE3\x80\x8D", "\xE3\x80\x8E", "\xE3\x80\x8F"}},                  // 「 」, 『 』
    {"zh-hant", {"\xE3\x80\x8C", "\xE3\x80\x8D", "\xE3\x80\x8E", "\xE3\x80\x8F"}},             // 「 」, 『 』
};

const QuotationMarks& quotationMarksFor(const std::string& tag) {
  const std::string whole = language_tag::normalised(tag);
  const std::string language = language_tag::primaryOf(tag);  // "de" for "ger" too
  for (const QuotationRow& row : kQuotationRows) {
    if (language == row.tag || language_tag::hasPrimary(whole, row.tag)) return row.marks;
  }
  return kEnglishQuotationMarks;
}

}  // namespace

TypographyProfile TypographyProfile::forLanguage(const std::string& tag) {
  using language_tag::CjkRegion;
  using language_tag::hasPrimary;
  const std::string t = language_tag::normalised(tag);
  const CjkRegion region = language_tag::cjkRegionOf(tag);
  TypographyProfile p;
  p.quotationMarks = region == CjkRegion::TraditionalChinese ? &quotationMarksFor("zh-hant") : &quotationMarksFor(tag);
  p.hyphenator = Hyphenator::forLanguage(tag);
  p.shapingLanguage = ot::languageTagsFor(t.c_str());
  p.dottedI = hasPrimary(t, "tr") || hasPrimary(t, "az");
  const bool arabicScript = language_tag::isArabicScript(tag);
  p.shapedScript = language_tag::indicScriptOf(tag) != nullptr || arabicScript || language_tag::isMyanmarScript(tag);

  if (region != CjkRegion::None && region != CjkRegion::Korean) {
    p.breaking = Breaking::BetweenCharacters;
    p.justify = Justify::BetweenCharacters;
    p.punctuation = region == CjkRegion::Japanese             ? Punctuation::Japanese
                    : region == CjkRegion::TraditionalChinese ? Punctuation::TraditionalChinese
                                                              : Punctuation::SimplifiedChinese;
    p.columnMarks = region == CjkRegion::Japanese             ? ColumnMarks::Standard
                    : region == CjkRegion::TraditionalChinese ? ColumnMarks::Centred
                                                              : ColumnMarks::Mainland;
    p.untaggedChinese = region == CjkRegion::ChineseAmbiguous;
    p.cjkLatinGap = true;
    p.wholeEmGrid = true;
    p.verticalAllowed = true;
    p.cjkRepertoire = true;
    if (region != CjkRegion::Japanese) p.defaultIndentEms = 2;
  } else if (region == CjkRegion::Korean) {
    // Korean spaces its words and uses Western punctuation (KLREQ): the Simplified Chinese table only meets
    // the rare CJK mark, and there is no grid and no CJK-Latin gap.
    p.breaking = Breaking::KoreanWords;
    p.verticalAllowed = true;
    p.cjkRepertoire = true;
  } else if (language_tag::isHebrewScript(tag) || arabicScript) {
    p.direction = Direction::RightToLeft;
    p.hyphenator = nullptr;
  }
  return p;
}

TypographyProfile TypographyProfile::forColumns() const {
  TypographyProfile p = *this;
  if (untaggedChinese) {
    p.punctuation = Punctuation::TraditionalChinese;
    p.columnMarks = ColumnMarks::Centred;
  }
  return p;
}
