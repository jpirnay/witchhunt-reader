#include "TypographyProfile.h"

#include <OtShaper.h>

#include "LanguageTag.h"
#include "hyphenation/Hyphenator.h"

TypographyProfile TypographyProfile::forLanguage(const std::string& tag) {
  using language_tag::CjkRegion;
  using language_tag::hasPrimary;
  const std::string t = language_tag::normalised(tag);
  const CjkRegion region = language_tag::cjkRegionOf(tag);
  TypographyProfile p;
  p.hyphenator = Hyphenator::forLanguage(tag);
  p.shapingLanguage = ot::languageTagsFor(tag.c_str());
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
  } else if (hasPrimary(t, "he") || hasPrimary(t, "iw") || hasPrimary(t, "yi") || arabicScript) {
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
