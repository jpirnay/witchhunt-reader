#include <gtest/gtest.h>

#include <string>

#include "../../lib/Epub/Epub/css/CssParser.h"
#include "../../lib/Epub/Epub/parsers/HtmlDirectionality.h"

// A CSS length's number as CssLength holds it (16.16, its magnitude rounded up).
inline int32_t cssNumber(const int64_t n, const int64_t d = 1) { return CssLength::of(n, d, CssUnit::Pixels).value; }

TEST(CssParserDeclarations, InlineUnderlineLineThrough) {
  const CssStyle style = CssParser::parseInlineStyle("text-decoration: underline line-through");
  ASSERT_TRUE(style.hasTextDecoration());
  ASSERT_EQ(style.textDecoration, CssTextDecoration::UnderlineLineThrough);
}

TEST(CssParserDeclarations, InlineLineThroughUnderlineOrderInsensitive) {
  const CssStyle style = CssParser::parseInlineStyle("text-decoration: line-through underline");
  ASSERT_TRUE(style.hasTextDecoration());
  ASSERT_EQ(style.textDecoration, CssTextDecoration::UnderlineLineThrough);
}

TEST(CssParserDeclarations, InlineTextDecorationNormalization) {
  const CssStyle style = CssParser::parseInlineStyle("TEXT-DECORATION : LINE-THROUGH ;");
  ASSERT_TRUE(style.hasTextDecoration());
  ASSERT_EQ(style.textDecoration, CssTextDecoration::LineThrough);
}

// `img { height: 100%; ...; height: auto; width: 100% }` — the later `auto` has to win. Dropping
// it as unparseable left the 100% standing, which sized the image box to the whole viewport while
// the decoder filled only the aspect-correct top of it; the rest replayed as a black band.
TEST(CssParserDeclarations, ImageHeightAutoClearsEarlierLength) {
  const CssStyle style = CssParser::parseInlineStyle("height: 100%; width: 100%; height: auto");
  ASSERT_TRUE(style.hasImageWidth());
  ASSERT_FALSE(style.hasImageHeight());
}

// Order still matters the other way round: a length after the auto wins.
TEST(CssParserDeclarations, ImageHeightLengthAfterAutoWins) {
  const CssStyle style = CssParser::parseInlineStyle("height: auto; height: 2em");
  ASSERT_TRUE(style.hasImageHeight());
  ASSERT_EQ(style.imageHeight.unit, CssUnit::Em);
}

// The auto marker must survive the cascade merge, so a more specific rule saying `width: auto`
// clears a length a less specific one set.
TEST(CssParserDeclarations, ImageWidthAutoOverridesLowerPriorityRule) {
  CssStyle resolved = CssParser::parseInlineStyle("width: 50%");
  resolved.applyOver(CssParser::parseInlineStyle("width: auto"));
  ASSERT_FALSE(resolved.hasImageWidth());
}

// Unsupported keywords stay ignored — only auto and the CSS-wide keywords that resolve to it
// clear the property.
TEST(CssParserDeclarations, ImageHeightUnknownKeywordIgnored) {
  const CssStyle style = CssParser::parseInlineStyle("height: 100%; height: fit-content");
  ASSERT_TRUE(style.hasImageHeight());
  ASSERT_EQ(style.imageHeight.unit, CssUnit::Percent);
}

TEST(CssParserDeclarations, ImageWidthImportant) {
  const CssStyle style = CssParser::parseInlineStyle("width: 50% !important");
  ASSERT_TRUE(style.hasImageWidth());
  ASSERT_EQ(style.imageWidth.unit, CssUnit::Percent);
  ASSERT_EQ(style.imageWidth.value, cssNumber(50));
}

// `height: 100vh` on a cover was read as 100 px: the number was kept and the unit dropped.
TEST(CssParserDeclarations, ViewportUnitsKeepTheirUnit) {
  const CssStyle cover = CssParser::parseInlineStyle("HEIGHT: 100VH");
  ASSERT_TRUE(cover.hasImageHeight());
  EXPECT_EQ(CssUnit::ViewportHeight, cover.imageHeight.unit);
  EXPECT_EQ(cssNumber(100), cover.imageHeight.value);
  const CssStyle sized = CssParser::parseInlineStyle("width: 12.5vw; height: 30vmin");
  EXPECT_EQ(CssUnit::ViewportWidth, sized.imageWidth.unit);
  EXPECT_EQ(cssNumber(125, 10), sized.imageWidth.value);
  EXPECT_EQ(CssUnit::ViewportMin, sized.imageHeight.unit);
  EXPECT_EQ(CssUnit::ViewportMax, CssParser::parseInlineStyle("height: 40vmax").imageHeight.unit);
  // Every property a length is read for, not only an image's size.
  const CssStyle block = CssParser::parseInlineStyle("margin: 25vh 5vw; text-indent: 3vw; padding-bottom: 1vmax");
  EXPECT_EQ(CssUnit::ViewportHeight, block.marginTop.unit);
  EXPECT_EQ(CssUnit::ViewportWidth, block.marginRight.unit);
  EXPECT_EQ(CssUnit::ViewportHeight, block.marginBottom.unit);
  EXPECT_EQ(CssUnit::ViewportWidth, block.textIndent.unit);
  EXPECT_EQ(CssUnit::ViewportMax, block.paddingBottom.unit);
}

// svh, lvh and dvh differ only where a browser's toolbars come and go; a page has none.
TEST(CssParserDeclarations, SmallLargeAndDynamicViewportUnitsAreThePlainOnes) {
  const struct {
    const char* declaration;
    CssUnit unit;
  } cases[] = {
      {"height: 100svh", CssUnit::ViewportHeight}, {"height: 100lvh", CssUnit::ViewportHeight},
      {"height: 100dvh", CssUnit::ViewportHeight}, {"height: 50svw", CssUnit::ViewportWidth},
      {"height: 50dvmin", CssUnit::ViewportMin},   {"height: 50lvmax", CssUnit::ViewportMax},
  };
  for (const auto& c : cases) {
    const CssStyle style = CssParser::parseInlineStyle(c.declaration);
    ASSERT_TRUE(style.hasImageHeight()) << c.declaration;
    EXPECT_EQ(c.unit, style.imageHeight.unit) << c.declaration;
  }
}

// Issue #388: every value but `none` used to read as Block, so a <span> styled display:inline
// could not be told from one styled display:block -- and the parser lays out only the latter
// as a block. Block-level values are Block; every other shown value is Inline.
TEST(CssParserDeclarations, DisplayKeepsBlockAndInlineApart) {
  const struct {
    const char* declaration;
    CssDisplay want;
  } cases[] = {
      {"display: block", CssDisplay::Block},         {"display: list-item", CssDisplay::Block},
      {"display: table", CssDisplay::Block},         {"display: inline", CssDisplay::Inline},
      {"display: inline-block", CssDisplay::Inline}, {"display: table-cell", CssDisplay::Inline},
      {"display: none", CssDisplay::None},           {"DISPLAY: BLOCK !important", CssDisplay::Block},
  };
  for (const auto& c : cases) {
    const CssStyle style = CssParser::parseInlineStyle(c.declaration);
    ASSERT_TRUE(style.hasDisplay()) << c.declaration;
    EXPECT_EQ(static_cast<int>(style.display), static_cast<int>(c.want)) << c.declaration;
  }
}

// vertical-align keeps the keywords that place an inline image in its line, beside super, sub and baseline. A length
// or a percentage is not kept.
TEST(CssParserDeclarations, VerticalAlignKeepsTheImageKeywords) {
  const struct {
    const char* declaration;
    CssVerticalAlign want;
  } cases[] = {
      {"vertical-align: baseline", CssVerticalAlign::Baseline},
      {"vertical-align: super", CssVerticalAlign::Super},
      {"vertical-align: sub", CssVerticalAlign::Sub},
      {"vertical-align: middle", CssVerticalAlign::Middle},
      {"vertical-align: text-top", CssVerticalAlign::TextTop},
      {"vertical-align: text-bottom", CssVerticalAlign::TextBottom},
      {"vertical-align: top", CssVerticalAlign::Top},
      {"VERTICAL-ALIGN: BOTTOM !important", CssVerticalAlign::Bottom},
  };
  for (const auto& c : cases) {
    const CssStyle style = CssParser::parseInlineStyle(c.declaration);
    ASSERT_TRUE(style.hasVerticalAlign()) << c.declaration;
    EXPECT_EQ(static_cast<int>(style.verticalAlign), static_cast<int>(c.want)) << c.declaration;
  }
}

// A length is the baseline raised by it, in sixteenths of an em (ex half an em, px and pt at the 16 px medium), or a
// percentage of the line height. One that rounds to nothing is not kept, nor is a unit the reader has no use for.
TEST(CssParserDeclarations, VerticalAlignKeepsALengthCompactly) {
  const struct {
    const char* declaration;
    int shift;
    bool percent;
  } cases[] = {
      {"vertical-align: -0.2em", -3, false}, {"vertical-align: 0.25rem", 4, false},
      {"vertical-align: -0.5ex", -4, false}, {"vertical-align: 3px", 3, false},
      {"vertical-align: -6pt", -8, false},   {"vertical-align: -20%", -20, true},
      {"vertical-align: 40em", 127, false},  {"vertical-align: -9em", -127, false},
  };
  for (const auto& c : cases) {
    const CssStyle style = CssParser::parseInlineStyle(c.declaration);
    ASSERT_TRUE(style.hasVerticalAlign()) << c.declaration;
    EXPECT_EQ(static_cast<int>(CssVerticalAlign::Baseline), static_cast<int>(style.verticalAlign)) << c.declaration;
    EXPECT_EQ(c.shift, style.verticalAlignShift) << c.declaration;
    EXPECT_EQ(c.percent, style.verticalAlignPercent) << c.declaration;
  }
  for (const char* declaration : {"vertical-align: 0", "vertical-align: 0.01em", "vertical-align: 3vh",
                                  "vertical-align: 2", "vertical-align: inherit"}) {
    EXPECT_FALSE(CssParser::parseInlineStyle(declaration).hasVerticalAlign()) << declaration;
  }
  // A later keyword replaces a length, and a later length a keyword.
  const CssStyle keyword = CssParser::parseInlineStyle("vertical-align: -0.2em; vertical-align: middle");
  EXPECT_EQ(static_cast<int>(CssVerticalAlign::Middle), static_cast<int>(keyword.verticalAlign));
  EXPECT_EQ(0, keyword.verticalAlignShift);
  const CssStyle length = CssParser::parseInlineStyle("vertical-align: sub; vertical-align: 10%");
  EXPECT_EQ(static_cast<int>(CssVerticalAlign::Baseline), static_cast<int>(length.verticalAlign));
  EXPECT_EQ(10, length.verticalAlignShift);
  EXPECT_TRUE(length.verticalAlignPercent);
  // An unknown value leaves the length before it.
  const CssStyle kept = CssParser::parseInlineStyle("vertical-align: -0.5em; vertical-align: auto");
  EXPECT_EQ(-8, kept.verticalAlignShift);
}

TEST(CssParserDeclarations, AVerticalAlignLengthCascadesWithItsKeyword) {
  CssStyle style = CssParser::parseInlineStyle("vertical-align: -0.5em");
  style.applyOver(CssParser::parseInlineStyle("vertical-align: top"));
  EXPECT_EQ(static_cast<int>(CssVerticalAlign::Top), static_cast<int>(style.verticalAlign));
  EXPECT_EQ(0, style.verticalAlignShift);
  CssStyle other = CssParser::parseInlineStyle("vertical-align: top");
  other.applyOver(CssParser::parseInlineStyle("vertical-align: 25%"));
  EXPECT_EQ(25, other.verticalAlignShift);
  EXPECT_TRUE(other.verticalAlignPercent);
  other.reset();
  EXPECT_EQ(0, other.verticalAlignShift);
  EXPECT_FALSE(other.verticalAlignPercent);
}

// A reader has a regular and a bold face. CSS picks between them: a weight above 500 takes the bold one, 500 and below
// the regular one (CSS Fonts 4, font matching). 501 to 699 read as regular once.
TEST(CssParserDeclarations, WeightsAbove500AreBold) {
  const auto weight = [](const char* css) { return CssParser::parseInlineStyle(css).fontWeight; };
  EXPECT_EQ(CssFontWeight::Normal, weight("font-weight: 100"));
  EXPECT_EQ(CssFontWeight::Normal, weight("font-weight: 400"));
  EXPECT_EQ(CssFontWeight::Normal, weight("font-weight: 500"));
  EXPECT_EQ(CssFontWeight::Bold, weight("font-weight: 501"));
  EXPECT_EQ(CssFontWeight::Bold, weight("font-weight: 600"));
  EXPECT_EQ(CssFontWeight::Bold, weight("font-weight: 700"));
  EXPECT_EQ(CssFontWeight::Bold, weight("font-weight: 900"));
}

// Regression: `!important` used to be stripped only by the dozen properties that called
// stripTrailingImportant themselves. Everything else compared the marker as part of the value
// and silently dropped the declaration. crosspoint-reader PR #3221.
TEST(CssParserDeclarations, ImportantStrippedForEveryProperty) {
  const CssStyle align = CssParser::parseInlineStyle("text-align: center !important");
  ASSERT_TRUE(align.hasTextAlign());
  ASSERT_EQ(static_cast<int>(align.textAlign), static_cast<int>(CssTextAlign::Center));

  const CssStyle weight = CssParser::parseInlineStyle("font-weight: bold !important");
  ASSERT_TRUE(weight.hasFontWeight());
  ASSERT_EQ(static_cast<int>(weight.fontWeight), static_cast<int>(CssFontWeight::Bold));

  const CssStyle decoration = CssParser::parseInlineStyle("text-decoration: underline !important");
  ASSERT_TRUE(decoration.hasTextDecoration());
  ASSERT_EQ(static_cast<int>(decoration.textDecoration), static_cast<int>(CssTextDecoration::Underline));

  const CssStyle indent = CssParser::parseInlineStyle("text-indent: 2em !important");
  ASSERT_TRUE(indent.hasTextIndent());
  ASSERT_EQ(indent.textIndent.value, cssNumber(2));

  // Shorthand: the marker has to go before the value is split on whitespace, or the last
  // component parses as "0 !important" and the whole declaration is dropped.
  const CssStyle margin = CssParser::parseInlineStyle("margin: 0 !important");
  ASSERT_TRUE(margin.hasMarginTop());
  ASSERT_EQ(margin.marginTop.value, cssNumber(0));
}

// Font-size absolute units and keywords resolve to body-relative multipliers:
// pt normalises against 12 pt, px against 16 px, the keywords take the CSS Fonts 4 scale
// (section 2.5's table of absolute-size keywords), smaller and larger one step of 1.2.
TEST(CssParserUnits, FontSizeKeywordsAndAbsoluteUnits) {
  struct Case {
    const char* decl;
    TextScale expected;
  };
  const Case cases[] = {
      {"font-size: 9pt", TextScale::ratio(3, 4)},
      {"font-size: 12pt", TextScale()},
      {"font-size: 24pt", TextScale::ratio(2, 1)},
      {"font-size: 8px", TextScale::ratio(1, 2)},
      {"font-size: 16px", TextScale()},
      {"font-size: 32px", TextScale::ratio(2, 1)},
      {"font-size: xx-small", TextScale::ratio(3, 5)},
      {"font-size: x-small", TextScale::ratio(3, 4)},
      {"font-size: small", TextScale::ratio(8, 9)},
      {"font-size: smaller", TextScale::ratio(5, 6)},
      {"font-size: medium", TextScale()},
      {"font-size: large", TextScale::ratio(6, 5)},
      {"font-size: larger", TextScale::ratio(6, 5)},
      {"font-size: x-large", TextScale::ratio(3, 2)},
      {"font-size: xx-large", TextScale::ratio(2, 1)},
      {"font-size: xxx-large", TextScale::ratio(3, 1)},
      {"font-size: 160%", TextScale::percent(160)},
      {"font-size: 1.4em", TextScale::percent(140)},
  };
  for (const auto& c : cases) {
    const CssStyle st = CssParser::parseInlineStyle(c.decl);
    EXPECT_TRUE(st.hasFontSizeMultiplier()) << c.decl;
    EXPECT_EQ(st.fontSizeMultiplier, c.expected) << c.decl;
  }

  // Unknown keyword must leave font-size undefined.
  const CssStyle bogus = CssParser::parseInlineStyle("font-size: enormous");
  EXPECT_FALSE(bogus.hasFontSizeMultiplier());
}

// em, % and smaller/larger scale the parent's size; rem, px, pt and the absolute keywords are the
// body's. The parser composes the first kind and starts over from the body for the second.
TEST(CssParserUnits, FontSizeKnowsWhatItIsRelativeTo) {
  for (const char* decl : {"font-size: 1.2em", "font-size: 80%", "font-size: smaller", "font-size: larger"}) {
    const CssStyle st = CssParser::parseInlineStyle(decl);
    EXPECT_TRUE(st.hasFontSizeMultiplier()) << decl;
    EXPECT_FALSE(st.fontSizeRootRelative) << decl;
  }
  for (const char* decl :
       {"font-size: 1.2rem", "font-size: 12pt", "font-size: 20px", "font-size: small", "font-size: medium"}) {
    const CssStyle st = CssParser::parseInlineStyle(decl);
    EXPECT_TRUE(st.hasFontSizeMultiplier()) << decl;
    EXPECT_TRUE(st.fontSizeRootRelative) << decl;
  }
  // The flag travels with the size through the cascade.
  CssStyle resolved = CssParser::parseInlineStyle("font-size: 1rem");
  resolved.applyOver(CssParser::parseInlineStyle("font-size: 0.9em"));
  EXPECT_FALSE(resolved.fontSizeRootRelative);
  resolved.applyOver(CssParser::parseInlineStyle("font-size: 14px"));
  EXPECT_TRUE(resolved.fontSizeRootRelative);
}

// A watermark span's `font-size: 1px` must read as invisible text; nothing meant to be read may.
// The line sits at a tenth of the body (CssStyle::kInvisibleFontSizeMultiplier), 1.6 px of 16 px.
TEST(CssParserUnits, FontSizeInvisibleOnlyBelowReadableSizes) {
  const char* const invisible[] = {"font-size: 1px",    "font-size: 0.5px",   "font-size: 1.5px", "font-size: 1pt",
                                   "font-size: 0.09em", "font-size: 0.05rem", "font-size: 9%"};
  for (const char* decl : invisible) {
    EXPECT_TRUE(CssParser::parseInlineStyle(decl).isFontSizeInvisible()) << decl;
  }

  // 10 % is the renderer's clamp case (test_font_sizes.epub): raised to the 30 % floor, not hidden.
  const char* const readable[] = {"font-size: 10%",   "font-size: 0.1em", "font-size: 2px",      "font-size: 2pt",
                                  "font-size: 0.2em", "font-size: 0.5em", "font-size: xx-small", "font-size: smaller",
                                  "font-size: 1em",   "color: white",     "font-size: inherit"};
  for (const char* decl : readable) {
    EXPECT_FALSE(CssParser::parseInlineStyle(decl).isFontSizeInvisible()) << decl;
  }

  // Zero is not a size the parser records (it stays inherited), so it is not invisible either:
  // the zero-size container idiom relies on its children re-declaring a size.
  EXPECT_FALSE(CssParser::parseInlineStyle("font-size: 0").isFontSizeInvisible());
  EXPECT_FALSE(CssParser::parseInlineStyle("font-size: 0px").isFontSizeInvisible());
}

// auto / avoid / avoid-page are an explicit "no break", kept so they can cancel an `always` from a
// rule they outrank; values that are not about pages leave the property unset.
TEST(CssParserDeclarations, PageBreakAvoidIsAnExplicitNoBreak) {
  for (const char* decl :
       {"page-break-before: always", "break-before: page", "page-break-before: left", "break-before: recto"}) {
    const CssStyle style = CssParser::parseInlineStyle(decl);
    EXPECT_TRUE(style.hasPageBreakBefore() && style.pageBreakBefore) << decl;
  }
  for (const char* decl : {"page-break-after: always", "break-after: page"}) {
    const CssStyle style = CssParser::parseInlineStyle(decl);
    EXPECT_TRUE(style.hasPageBreakAfter() && style.pageBreakAfter) << decl;
  }
  for (const char* decl : {"page-break-before: auto", "page-break-before: avoid", "break-before: avoid-page",
                           "page-break-before: always; page-break-before: avoid"}) {
    const CssStyle style = CssParser::parseInlineStyle(decl);
    EXPECT_TRUE(style.hasPageBreakBefore()) << decl;
    EXPECT_FALSE(style.pageBreakBefore) << decl;
  }
  for (const char* decl : {"break-after: column", "page-break-after: inherit"}) {
    EXPECT_FALSE(CssParser::parseInlineStyle(decl).hasPageBreakAfter()) << decl;
  }
  const CssStyle after = CssParser::parseInlineStyle("page-break-after: avoid");
  EXPECT_TRUE(after.hasPageBreakAfter());
  EXPECT_FALSE(after.pageBreakAfter);

  // An inline `avoid` cancels the stylesheet's `always`.
  CssStyle resolved = CssParser::parseInlineStyle("page-break-before: always");
  resolved.applyOver(CssParser::parseInlineStyle("page-break-before: auto"));
  EXPECT_FALSE(resolved.pageBreakBefore);
}

// `inherit` leaves the element to its parent: unset to the parser (has*() false), yet defined, so
// it beats a lower rule's value in the cascade. It used to read as normal / left / none, which
// cancelled the bold, italic, alignment or underline the element sat in.
TEST(CssParserDeclarations, InheritDefersToTheParent) {
  const CssStyle style = CssParser::parseInlineStyle("font-weight: inherit; font-style: inherit; text-align: inherit");
  EXPECT_FALSE(style.hasFontWeight());
  EXPECT_FALSE(style.hasFontStyle());
  EXPECT_FALSE(style.hasTextAlign());
  EXPECT_TRUE(style.defined.fontWeight && style.defined.fontStyle && style.defined.textAlign);

  EXPECT_FALSE(CssParser::parseInlineStyle("text-decoration: inherit").hasTextDecoration());
  EXPECT_FALSE(CssParser::parseInlineStyle("font-weight: bold; font-weight: inherit").hasFontWeight());
  const CssStyle later = CssParser::parseInlineStyle("font-weight: inherit; font-weight: bold");
  EXPECT_TRUE(later.hasFontWeight());
  EXPECT_EQ(later.fontWeight, CssFontWeight::Bold);
  // Explicit normal still resets.
  const CssStyle normal = CssParser::parseInlineStyle("font-style: normal");
  EXPECT_TRUE(normal.hasFontStyle());
  EXPECT_EQ(normal.fontStyle, CssFontStyle::Normal);

  // A more specific (here: inline) inherit cancels a stylesheet's bold.
  CssStyle resolved = CssParser::parseInlineStyle("font-weight: bold; text-align: center");
  resolved.applyOver(CssParser::parseInlineStyle("font-weight: inherit; text-align: inherit"));
  EXPECT_FALSE(resolved.hasFontWeight());
  EXPECT_FALSE(resolved.hasTextAlign());
}

// ---- How text runs: writing-mode, text-orientation, text-combine-upright, direction, unicode-bidi, start/end ----

// Every spelling a book uses: the unprefixed property, the EPUB 3.0 and WebKit prefixes (a calibre conversion keeps
// only -webkit-), and IE's, whose legacy values CSS Writing Modes 3 maps.
TEST(CssParserDeclarations, WritingModeSpellings) {
  const auto mode = [](const char* decl) { return CssParser::parseInlineStyle(decl).writingMode; };
  EXPECT_EQ(CssWritingMode::VerticalRl, mode("writing-mode: vertical-rl"));
  EXPECT_EQ(CssWritingMode::VerticalRl, mode("-webkit-writing-mode: vertical-rl"));
  EXPECT_EQ(CssWritingMode::VerticalLr, mode("-epub-writing-mode: vertical-lr"));
  EXPECT_EQ(CssWritingMode::VerticalRl, mode("-ms-writing-mode: tb-rl"));
  EXPECT_EQ(CssWritingMode::VerticalLr, mode("-ms-writing-mode: tb-lr"));
  EXPECT_EQ(CssWritingMode::VerticalRl, mode("writing-mode: tb"));
  EXPECT_EQ(CssWritingMode::HorizontalTb, mode("-ms-writing-mode: lr-tb"));
  EXPECT_EQ(CssWritingMode::HorizontalTb, mode("writing-mode: rl"));
  EXPECT_EQ(CssWritingMode::HorizontalTb, mode("writing-mode: horizontal-tb"));
  EXPECT_EQ(CssWritingMode::VerticalRl, mode("writing-mode: sideways-rl"));
  EXPECT_EQ(CssWritingMode::VerticalLr, mode("writing-mode: sideways-lr"));
  EXPECT_EQ(CssWritingMode::HorizontalTb, mode("writing-mode: initial"));
  EXPECT_EQ(CssWritingMode::VerticalRl, mode("WRITING-MODE : VERTICAL-RL !important"));
  EXPECT_EQ(CssWritingMode::Unset, mode("writing-mode: inherit"));
  EXPECT_EQ(CssWritingMode::Unset, mode("writing-mode: unset"));
  EXPECT_EQ(CssWritingMode::Unset, mode("writing-mode: diagonal"));
}

TEST(CssParserDeclarations, TextOrientationSpellings) {
  const auto orient = [](const char* decl) { return CssParser::parseInlineStyle(decl).textOrientation; };
  EXPECT_EQ(CssTextOrientation::Upright, orient("text-orientation: upright"));
  EXPECT_EQ(CssTextOrientation::Upright, orient("-epub-text-orientation: upright"));
  EXPECT_EQ(CssTextOrientation::Sideways, orient("-webkit-text-orientation: sideways"));
  EXPECT_EQ(CssTextOrientation::Sideways, orient("text-orientation: sideways-right"));
  EXPECT_EQ(CssTextOrientation::Mixed, orient("text-orientation: mixed"));
  EXPECT_EQ(CssTextOrientation::Mixed, orient("text-orientation: use-glyph-orientation"));
  EXPECT_EQ(CssTextOrientation::Mixed, orient("text-orientation: initial"));
  EXPECT_EQ(CssTextOrientation::Unset, orient("text-orientation: inherit"));
  EXPECT_EQ(CssTextOrientation::Unset, orient("text-orientation: diagonal"));
}

TEST(CssParserDeclarations, TextCombineSpellings) {
  const auto tcy = [](const char* decl) { return CssParser::parseInlineStyle(decl).textCombine; };
  EXPECT_EQ(CssTextCombine::All, tcy("text-combine-upright: all"));
  EXPECT_EQ(CssTextCombine::None, tcy("text-combine-upright: none"));
  EXPECT_EQ(CssTextCombine::Digits2, tcy("text-combine-upright: digits"));
  EXPECT_EQ(CssTextCombine::Digits4, tcy("text-combine-upright: digits 4"));
  EXPECT_EQ(CssTextCombine::All, tcy("-webkit-text-combine: horizontal"));
  EXPECT_EQ(CssTextCombine::None, tcy("-webkit-text-combine: none"));
  EXPECT_EQ(CssTextCombine::All, tcy("-epub-text-combine: horizontal"));
  EXPECT_EQ(CssTextCombine::Digits3, tcy("-epub-text-combine: horizontal 3"));
  EXPECT_EQ(CssTextCombine::Digits2, tcy("-ms-text-combine-horizontal: digits 2"));
  EXPECT_EQ(CssTextCombine::All, tcy("-ms-text-combine-horizontal: all"));
  EXPECT_EQ(CssTextCombine::None, tcy("text-combine-upright: initial"));
  EXPECT_EQ(CssTextCombine::Unset, tcy("text-combine-upright: digits 7"));  // outside 2-4: invalid
  EXPECT_EQ(CssTextCombine::Unset, tcy("text-combine-upright: inherit"));
}

TEST(CssParserDeclarations, DirectionValues) {
  const auto dir = [](const char* decl) { return CssParser::parseInlineStyle(decl).direction; };
  EXPECT_EQ(CssDirection::Rtl, dir("direction: rtl"));
  EXPECT_EQ(CssDirection::Ltr, dir("direction: ltr"));
  EXPECT_EQ(CssDirection::Ltr, dir("direction: initial"));
  EXPECT_EQ(CssDirection::Unset, dir("direction: auto"));  // only the HTML dir attribute has auto
  EXPECT_EQ(CssDirection::Unset, dir("direction: inherit"));
}

TEST(CssParserDeclarations, UnicodeBidiValues) {
  const auto bidi = [](const char* decl) { return CssParser::parseInlineStyle(decl).unicodeBidi; };
  EXPECT_EQ(CssUnicodeBidi::Normal, bidi("unicode-bidi: normal"));
  EXPECT_EQ(CssUnicodeBidi::Embed, bidi("unicode-bidi: embed"));
  EXPECT_EQ(CssUnicodeBidi::Isolate, bidi("unicode-bidi: isolate"));
  EXPECT_EQ(CssUnicodeBidi::BidiOverride, bidi("unicode-bidi: bidi-override"));
  EXPECT_EQ(CssUnicodeBidi::IsolateOverride, bidi("unicode-bidi: isolate-override"));
  EXPECT_EQ(CssUnicodeBidi::Plaintext, bidi("unicode-bidi: plaintext"));
  EXPECT_EQ(CssUnicodeBidi::Isolate, bidi("unicode-bidi: -webkit-isolate"));
  EXPECT_EQ(CssUnicodeBidi::IsolateOverride, bidi("unicode-bidi: -moz-isolate-override"));
  EXPECT_EQ(CssUnicodeBidi::Plaintext, bidi("unicode-bidi: -webkit-plaintext"));
  EXPECT_EQ(CssUnicodeBidi::Normal, bidi("unicode-bidi: initial"));
  EXPECT_EQ(CssUnicodeBidi::Unset, bidi("unicode-bidi: inherit"));
}

// Kept as themselves: they become left or right only along the element's direction (CssStyle::resolveLogical).
TEST(CssParserDeclarations, StartAndEndStayLogical) {
  EXPECT_EQ(CssTextAlign::Start, CssParser::parseInlineStyle("text-align: start").textAlign);
  EXPECT_EQ(CssTextAlign::End, CssParser::parseInlineStyle("text-align: end").textAlign);
}

// The last declaration wins across spellings, as CSS has it: they are one property.
TEST(CssParserDeclarations, TheLastSpellingWins) {
  EXPECT_EQ(CssWritingMode::HorizontalTb,
            CssParser::parseInlineStyle("-webkit-writing-mode: vertical-rl; writing-mode: horizontal-tb").writingMode);
  EXPECT_EQ(CssTextCombine::All,
            CssParser::parseInlineStyle("text-combine-upright: none; -webkit-text-combine: horizontal").textCombine);
}

// A more specific rule's value beats a less specific one's, through applyOver's ranks.
TEST(CssParserDeclarations, TheFlowPropertiesCascade) {
  CssStyle merged;
  uint32_t ranks[CssStyle::kCascadeProperties] = {};
  merged.applyOver(CssParser::parseInlineStyle("direction: ltr; unicode-bidi: isolate; writing-mode: vertical-lr"), 2,
                   ranks);
  merged.applyOver(CssParser::parseInlineStyle("direction: rtl; unicode-bidi: plaintext; writing-mode: vertical-rl; "
                                               "text-orientation: upright; text-combine-upright: all"),
                   1, ranks);
  EXPECT_EQ(CssDirection::Ltr, merged.direction);
  EXPECT_EQ(CssUnicodeBidi::Isolate, merged.unicodeBidi);
  EXPECT_EQ(CssWritingMode::VerticalLr, merged.writingMode);
  EXPECT_EQ(CssTextOrientation::Upright, merged.textOrientation);  // only the lower rule set these two
  EXPECT_EQ(CssTextCombine::All, merged.textCombine);
}

TEST(CssParserDeclarations, WhiteSpaceValues) {
  const auto ws = [](const char* decl) { return CssParser::parseInlineStyle(decl).whiteSpace; };
  EXPECT_EQ(CssWhiteSpace::Normal, ws("white-space: normal"));
  EXPECT_EQ(CssWhiteSpace::Nowrap, ws("white-space: nowrap"));
  EXPECT_EQ(CssWhiteSpace::Pre, ws("white-space: pre"));
  EXPECT_EQ(CssWhiteSpace::PreWrap, ws("white-space: pre-wrap"));
  EXPECT_EQ(CssWhiteSpace::PreLine, ws("white-space: pre-line"));
  EXPECT_EQ(CssWhiteSpace::BreakSpaces, ws("white-space: break-spaces"));
  EXPECT_EQ(CssWhiteSpace::PreWrap, ws("white-space: -moz-pre-wrap"));
  EXPECT_EQ(CssWhiteSpace::PreWrap, ws("white-space: -pre-wrap"));
  EXPECT_EQ(CssWhiteSpace::PreWrap, ws("white-space: -o-pre-wrap"));
  EXPECT_EQ(CssWhiteSpace::Normal, ws("white-space: initial"));
  EXPECT_EQ(CssWhiteSpace::Pre, ws("WHITE-SPACE : PRE !important"));
  // Inherited: inherit, unset and what is not known leave it to the parent.
  EXPECT_EQ(CssWhiteSpace::Unset, ws("white-space: inherit"));
  EXPECT_EQ(CssWhiteSpace::Unset, ws("white-space: unset"));
  EXPECT_EQ(CssWhiteSpace::Unset, ws("white-space: preserve-everything"));
  EXPECT_EQ(CssWhiteSpace::Pre, ws("white-space: normal; white-space: pre"));
}

TEST(CssParserDeclarations, TextTransformValuesAndCascade) {
  const auto tt = [](const char* decl) { return CssParser::parseInlineStyle(decl).textTransform; };
  EXPECT_EQ(CssTextTransform::Uppercase, tt("text-transform: uppercase"));
  EXPECT_EQ(CssTextTransform::Lowercase, tt("TEXT-TRANSFORM : LOWERCASE !important"));
  EXPECT_EQ(CssTextTransform::Capitalize, tt("text-transform: capitalize"));
  EXPECT_EQ(CssTextTransform::None, tt("text-transform: none"));
  EXPECT_EQ(CssTextTransform::None, tt("text-transform: initial"));
  EXPECT_EQ(CssTextTransform::Unset, tt("text-transform: inherit"));
  EXPECT_EQ(CssTextTransform::Uppercase, tt("text-transform: uppercase; text-transform: full-width"));
  EXPECT_TRUE(CssParser::parseInlineStyle("text-transform: none").anyDefined());
  CssStyle merged;
  uint32_t ranks[CssStyle::kCascadeProperties] = {};
  merged.applyOver(CssParser::parseInlineStyle("text-transform: uppercase"), 2, ranks);
  merged.applyOver(CssParser::parseInlineStyle("text-transform: none"), 1, ranks);
  EXPECT_EQ(CssTextTransform::Uppercase, merged.textTransform);
  merged.applyOver(CssParser::parseInlineStyle("text-transform: none"), 3, ranks);
  EXPECT_EQ(CssTextTransform::None, merged.textTransform);
  merged.reset();
  EXPECT_FALSE(merged.hasTextTransform());
}

TEST(CssParserDeclarations, WhiteSpaceKeepsWhatItSays) {
  using CssWhiteSpaces::keepsLineFeeds;
  using CssWhiteSpaces::keepsSpaces;
  EXPECT_FALSE(keepsSpaces(CssWhiteSpace::Unset) || keepsLineFeeds(CssWhiteSpace::Unset));
  EXPECT_FALSE(keepsSpaces(CssWhiteSpace::Normal) || keepsLineFeeds(CssWhiteSpace::Normal));
  EXPECT_FALSE(keepsSpaces(CssWhiteSpace::Nowrap) || keepsLineFeeds(CssWhiteSpace::Nowrap));
  EXPECT_TRUE(keepsSpaces(CssWhiteSpace::Pre) && keepsLineFeeds(CssWhiteSpace::Pre));
  EXPECT_TRUE(keepsSpaces(CssWhiteSpace::PreWrap) && keepsLineFeeds(CssWhiteSpace::PreWrap));
  EXPECT_TRUE(keepsSpaces(CssWhiteSpace::BreakSpaces) && keepsLineFeeds(CssWhiteSpace::BreakSpaces));
  EXPECT_FALSE(keepsSpaces(CssWhiteSpace::PreLine));
  EXPECT_TRUE(keepsLineFeeds(CssWhiteSpace::PreLine));
}

TEST(CssParserDeclarations, WhiteSpaceCascades) {
  CssStyle merged;
  uint32_t ranks[CssStyle::kCascadeProperties] = {};
  merged.applyOver(CssParser::parseInlineStyle("white-space: pre"), 2, ranks);
  merged.applyOver(CssParser::parseInlineStyle("white-space: normal"), 1, ranks);
  EXPECT_EQ(CssWhiteSpace::Pre, merged.whiteSpace);
  merged.applyOver(CssParser::parseInlineStyle("white-space: pre-line"), 3, ranks);
  EXPECT_EQ(CssWhiteSpace::PreLine, merged.whiteSpace);
  merged.applyOver(CssParser::parseInlineStyle("white-space: inherit"), 4, ranks);
  EXPECT_EQ(CssWhiteSpace::PreLine, merged.whiteSpace);
}

TEST(CssParserDeclarations, InitialLetterValues) {
  const auto letter = [](const char* decl) { return CssParser::parseInlineStyle(decl).initialLetter; };
  using CssInitialLetter::pack;
  EXPECT_EQ(pack(3, 0), letter("initial-letter: 3"));
  EXPECT_EQ(pack(3, 0), letter("-webkit-initial-letter: 3"));
  EXPECT_EQ(pack(3, 2), letter("initial-letter: 3 2"));
  EXPECT_EQ(pack(3, 0), letter("initial-letter: 2.6"));  // a fractional size rounds
  EXPECT_EQ(pack(3, 0), letter("initial-letter: 3 drop"));
  EXPECT_EQ(pack(3, 1), letter("initial-letter: 3 raise"));
  EXPECT_EQ(pack(3, 1), letter("initial-letter: raise 3"));
  EXPECT_EQ(pack(15, 0), letter("initial-letter: 40"));
  EXPECT_EQ(pack(4, 6), letter("INITIAL-LETTER: 4 6 !important"));
  EXPECT_EQ(CssInitialLetter::kNormal, letter("initial-letter: normal"));
  EXPECT_EQ(CssInitialLetter::kNormal, letter("initial-letter: initial"));
  for (const char* unread : {"initial-letter: inherit", "initial-letter: 0", "initial-letter: 3 1.5",
                             "initial-letter: 3 0", "initial-letter: big", "initial-letter: 3 sideways"}) {
    EXPECT_EQ(0, letter(unread)) << unread;
  }
  EXPECT_EQ(pack(2, 0), letter("-webkit-initial-letter: 3; initial-letter: 2"));  // one property: the last wins
}

TEST(CssParserDeclarations, InitialLetterNamesADropCapFromTwoLines) {
  EXPECT_EQ(3, CssParser::parseInlineStyle("initial-letter: 3 1").initialLetterLines());
  EXPECT_EQ(2, CssParser::parseInlineStyle("initial-letter: 2").initialLetterLines());
  EXPECT_EQ(0, CssParser::parseInlineStyle("initial-letter: 1").initialLetterLines());
  EXPECT_EQ(0, CssParser::parseInlineStyle("initial-letter: normal").initialLetterLines());
  EXPECT_EQ(0, CssStyle{}.initialLetterLines());
  EXPECT_EQ(1, CssInitialLetter::sink(CssParser::parseInlineStyle("initial-letter: 3 raise").initialLetter));
  EXPECT_EQ(3, CssInitialLetter::sink(CssParser::parseInlineStyle("initial-letter: 3").initialLetter));
}

TEST(CssParserDeclarations, InitialLetterCascades) {
  CssStyle merged;
  uint32_t ranks[CssStyle::kCascadeProperties] = {};
  merged.applyOver(CssParser::parseInlineStyle("initial-letter: 3"), 2, ranks);
  merged.applyOver(CssParser::parseInlineStyle("initial-letter: 2"), 1, ranks);
  EXPECT_EQ(3, merged.initialLetterLines());
  // `normal` in a more specific rule takes the drop cap away.
  merged.applyOver(CssParser::parseInlineStyle("initial-letter: normal"), 3, ranks);
  EXPECT_EQ(0, merged.initialLetterLines());
  EXPECT_TRUE(merged.hasInitialLetter());
}

TEST(CssParserSupports, OnlyAnInitialLetterTestHolds) {
  for (const char* holds :
       {"supports (initial-letter: 3)", "supports (-webkit-initial-letter: 3)", "SUPPORTS (Initial-Letter: 2 1)",
        "supports (initial-letter: 3) or (-webkit-initial-letter: 3)",
        "supports ((initial-letter: 3) or (-webkit-initial-letter: 3))",
        "supports (initial-letter: 3) and (-webkit-initial-letter: 3)", "supports(initial-letter:3)"}) {
    EXPECT_TRUE(CssParser::supportsInitialLetter(holds)) << holds;
  }
  for (const char* fails :
       {"supports not (initial-letter: 3)", "supports (not (initial-letter: 3))", "supports (display: grid)",
        "supports (initial-letter: 3) and (display: grid)", "supports (initial-letter: 3) or (display: grid)",
        "supports selector(p::first-letter)", "supports (initial-letter: big)", "supports (initial-letter)", "supports",
        "media screen", "supports (initial-letter: calc(3))", "supportsx (initial-letter: 3)"}) {
    EXPECT_FALSE(CssParser::supportsInitialLetter(fails)) << fails;
  }
}

TEST(CssParserDeclarations, AStyleWithOnlyAFlowPropertySaysSomething) {
  EXPECT_TRUE(CssParser::parseInlineStyle("white-space: pre").anyDefined());
  EXPECT_TRUE(CssParser::parseInlineStyle("initial-letter: 3").anyDefined());
  EXPECT_TRUE(CssParser::parseInlineStyle("writing-mode: vertical-rl").anyDefined());
  EXPECT_TRUE(CssParser::parseInlineStyle("unicode-bidi: isolate").anyDefined());
  EXPECT_TRUE(CssParser::parseInlineStyle("text-combine-upright: none").anyDefined());
  EXPECT_FALSE(CssParser::parseInlineStyle("writing-mode: inherit").anyDefined());
  EXPECT_FALSE(CssStyle{}.anyDefined());
}

// ---- resolveLogical: what layout reads, along the element's writing mode and direction ----

// margin: 1px 2px 3px 4px is top 1, right 2, bottom 3, left 4.
TEST(CssLogical, VerticalRlTurnsTheBox) {
  CssStyle s =
      CssParser::parseInlineStyle("margin: 1px 2px 3px 4px; padding: 5px 6px 7px 8px; width: 9px; height: 10px");
  s.resolveLogical(CssWritingMode::VerticalRl, CssDirection::Unset);
  EXPECT_EQ(cssNumber(2), s.marginTop.value);     // block-start: right
  EXPECT_EQ(cssNumber(3), s.marginRight.value);   // inline-end: bottom
  EXPECT_EQ(cssNumber(4), s.marginBottom.value);  // block-end: left
  EXPECT_EQ(cssNumber(1), s.marginLeft.value);    // inline-start: top
  EXPECT_EQ(cssNumber(6), s.paddingTop.value);
  EXPECT_EQ(cssNumber(7), s.paddingRight.value);
  EXPECT_EQ(cssNumber(8), s.paddingBottom.value);
  EXPECT_EQ(cssNumber(5), s.paddingLeft.value);
  EXPECT_EQ(cssNumber(10), s.imageWidth.value);  // inline size: height
  EXPECT_EQ(cssNumber(9), s.imageHeight.value);  // block size: width
}

TEST(CssLogical, VerticalLrTurnsTheBox) {
  CssStyle s = CssParser::parseInlineStyle("margin: 1px 2px 3px 4px");
  s.resolveLogical(CssWritingMode::VerticalLr, CssDirection::Unset);
  EXPECT_EQ(cssNumber(4), s.marginTop.value);     // block-start: left
  EXPECT_EQ(cssNumber(3), s.marginRight.value);   // inline-end: bottom
  EXPECT_EQ(cssNumber(2), s.marginBottom.value);  // block-end: right
  EXPECT_EQ(cssNumber(1), s.marginLeft.value);    // inline-start: top
}

TEST(CssLogical, DefinedBitsTurnWithTheirValues) {
  CssStyle s = CssParser::parseInlineStyle("margin-right: 2em; height: auto");
  s.resolveLogical(CssWritingMode::VerticalRl, CssDirection::Unset);
  EXPECT_TRUE(s.hasMarginTop());
  EXPECT_EQ(CssUnit::Em, s.marginTop.unit);
  EXPECT_FALSE(s.hasMarginRight());
  EXPECT_FALSE(s.hasMarginBottom());
  EXPECT_FALSE(s.hasMarginLeft());
  EXPECT_TRUE(s.defined.imageWidth);  // the explicit auto travels with its axis
  EXPECT_FALSE(s.hasImageWidth());
  EXPECT_FALSE(s.defined.imageHeight);
}

TEST(CssLogical, HorizontalLeavesTheBox) {
  CssStyle s = CssParser::parseInlineStyle("margin: 1px 2px 3px 4px; width: 9px");
  s.resolveLogical(CssWritingMode::HorizontalTb, CssDirection::Rtl);
  EXPECT_EQ(cssNumber(1), s.marginTop.value);
  EXPECT_EQ(cssNumber(4), s.marginLeft.value);  // margins are physical in CSS: direction does not mirror them
  EXPECT_EQ(cssNumber(9), s.imageWidth.value);
  CssStyle unset = CssParser::parseInlineStyle("margin: 1px 2px 3px 4px");
  unset.resolveLogical(CssWritingMode::Unset, CssDirection::Unset);  // reads as horizontal-tb
  EXPECT_EQ(cssNumber(2), unset.marginRight.value);
}

TEST(CssLogical, StartAndEndFollowTheDirection) {
  const auto align = [](const CssTextAlign a, const CssDirection d) {
    CssStyle s;
    s.textAlign = a;
    s.defined.textAlign = 1;
    s.resolveLogical(CssWritingMode::Unset, d);
    return s.textAlign;
  };
  EXPECT_EQ(CssTextAlign::Start, align(CssTextAlign::Start, CssDirection::Unset));  // the layout resolves it
  EXPECT_EQ(CssTextAlign::Right, align(CssTextAlign::Start, CssDirection::Rtl));
  EXPECT_EQ(CssTextAlign::Left, align(CssTextAlign::End, CssDirection::Rtl));
  EXPECT_EQ(CssTextAlign::Right, align(CssTextAlign::End, CssDirection::Ltr));
  EXPECT_EQ(CssTextAlign::Start, align(CssTextAlign::Start, CssDirection::Auto));  // until the text decides
  EXPECT_EQ(CssTextAlign::End, align(CssTextAlign::End, CssDirection::Unset));
  EXPECT_EQ(CssTextAlign::End, align(CssTextAlign::End, CssDirection::Auto));
  EXPECT_EQ(CssTextAlign::Center, align(CssTextAlign::Center, CssDirection::Rtl));
}

// ---- HTML's dir, <bdo> and <bdi> ----

TEST(HtmlDirectionality, DirSetsDirectionAndIsolates) {
  CssStyle s;
  applyHtmlDirectionality(s, "p", "rtl");
  EXPECT_EQ(CssDirection::Rtl, s.direction);
  EXPECT_EQ(CssUnicodeBidi::Isolate, s.unicodeBidi);
}

TEST(HtmlDirectionality, ValuesAreCaseInsensitiveAndAnythingElseIsAbsent) {
  CssStyle a, b;
  applyHtmlDirectionality(a, "div", "AUTO");
  applyHtmlDirectionality(b, "div", "sideways");
  EXPECT_EQ(CssDirection::Auto, a.direction);
  EXPECT_EQ(CssDirection::Unset, b.direction);
  EXPECT_EQ(CssUnicodeBidi::Unset, b.unicodeBidi);
}

TEST(HtmlDirectionality, BdoOverridesAndBdiIsolatesWithAutoDirection) {
  CssStyle bdo, bdi, bdiRtl;
  applyHtmlDirectionality(bdo, "bdo", "ltr");
  applyHtmlDirectionality(bdi, "bdi", "");
  applyHtmlDirectionality(bdiRtl, "bdi", "rtl");
  EXPECT_EQ(CssUnicodeBidi::IsolateOverride, bdo.unicodeBidi);
  EXPECT_EQ(CssDirection::Ltr, bdo.direction);
  EXPECT_EQ(CssUnicodeBidi::Isolate, bdi.unicodeBidi);
  EXPECT_EQ(CssDirection::Auto, bdi.direction);
  EXPECT_EQ(CssDirection::Rtl, bdiRtl.direction);
}

TEST(HtmlDirectionality, AuthorCssBeatsTheAttribute) {
  CssStyle s = CssParser::parseInlineStyle("direction: ltr; unicode-bidi: plaintext");
  applyHtmlDirectionality(s, "p", "rtl");
  EXPECT_EQ(CssDirection::Ltr, s.direction);
  EXPECT_EQ(CssUnicodeBidi::Plaintext, s.unicodeBidi);
}

TEST(HtmlDirectionality, NoAttributeChangesNothing) {
  CssStyle s;
  applyHtmlDirectionality(s, "span", "");
  EXPECT_FALSE(s.anyDefined());
}

// --- text-emphasis-style ---

TEST(CssTextEmphasis, ParsesStyleAndShorthandWithVendorPrefixes) {
  CssStyle style = CssParser::parseInlineStyle("text-emphasis-style: sesame");
  ASSERT_TRUE(style.hasTextEmphasis());
  EXPECT_EQ(style.textEmphasis, TextEmphasis::Sesame);

  style = CssParser::parseInlineStyle("-epub-text-emphasis-style: filled sesame");
  ASSERT_TRUE(style.hasTextEmphasis());
  EXPECT_EQ(style.textEmphasis, TextEmphasis::Sesame);

  style = CssParser::parseInlineStyle("-webkit-text-emphasis: open dot red");
  ASSERT_TRUE(style.hasTextEmphasis());
  EXPECT_EQ(style.textEmphasis, TextEmphasis::Dot | TextEmphasis::kOpen);

  style = CssParser::parseInlineStyle("text-emphasis: filled");
  ASSERT_TRUE(style.hasTextEmphasis());
  EXPECT_EQ(style.textEmphasis, TextEmphasis::Circle);

  style = CssParser::parseInlineStyle("text-emphasis-style: none");
  EXPECT_TRUE(style.hasTextEmphasis());
  EXPECT_EQ(style.textEmphasis, 0);
}

TEST(CssTextEmphasis, AStringMarkIsNotSupported) {
  const CssStyle style = CssParser::parseInlineStyle("text-emphasis-style: '*'");
  EXPECT_FALSE(style.hasTextEmphasis());
}
