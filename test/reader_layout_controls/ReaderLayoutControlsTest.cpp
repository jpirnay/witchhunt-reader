// What a press on each of the reader bars' Layout controls does to the values behind it (ReaderLayout::press), and the
// round of the scopes those values apply to.
#include <gtest/gtest.h>

#include "ReaderLayoutControls.h"

using ReaderLayout::Control;

namespace {

// The built-in families' sizes: enough for the controls that do not step through them.
ReaderSizeList sizes() { return ReaderSizeList::builtin(); }

ReaderLayoutValues someValues() {
  ReaderLayoutValues values;
  values.fontSize = 14;
  values.lineSpacing = static_cast<uint8_t>(LineSpacingStep::Pct100);
  values.marginHorizontal = 10;
  values.paragraphAlignment = CrossPointSettings::JUSTIFIED;
  values.textDarkness = CrossPointSettings::DARKNESS_DARK;
  values.embeddedStyle = true;
  return values;
}

}  // namespace

TEST(ReaderLayoutControls, TheSizeStepsThroughTheFontsSizesAndStopsAtItsEnds) {
  const ReaderSizeList list = sizes();
  ASSERT_GE(list.count, 2);
  ReaderLayoutValues values = someValues();
  values.fontSize = list.points[0];
  EXPECT_FALSE(ReaderLayout::press(values, Control::Size, -1, list));
  EXPECT_TRUE(ReaderLayout::press(values, Control::Size, +1, list));
  EXPECT_EQ(values.fontSize, list.points[1]);
  values.fontSize = list.points[list.count - 1];
  EXPECT_FALSE(ReaderLayout::press(values, Control::Size, +1, list));
  EXPECT_TRUE(ReaderLayout::press(values, Control::Size, -1, list));
  EXPECT_EQ(values.fontSize, list.points[list.count - 2]);
}

TEST(ReaderLayoutControls, LineSpacingRunsFromTheTightestStepToTheBooksOwn) {
  ReaderLayoutValues values = someValues();
  values.lineSpacing = 0;
  EXPECT_FALSE(ReaderLayout::press(values, Control::Line, -1, sizes()));
  values.lineSpacing = static_cast<uint8_t>(LineSpacingStep::FromBook);
  EXPECT_FALSE(ReaderLayout::press(values, Control::Line, +1, sizes()));
  EXPECT_TRUE(ReaderLayout::press(values, Control::Line, -1, sizes()));
  EXPECT_EQ(values.lineSpacing, static_cast<uint8_t>(LineSpacingStep::Pct175));
}

TEST(ReaderLayoutControls, TheMarginStepsAsTheSettingDoesWithinItsRange) {
  ReaderLayoutValues values = someValues();
  values.marginHorizontal = CrossPointSettings::SCREEN_MARGIN_MIN;
  EXPECT_FALSE(ReaderLayout::press(values, Control::Margin, -1, sizes()));
  EXPECT_TRUE(ReaderLayout::press(values, Control::Margin, +1, sizes()));
  EXPECT_EQ(values.marginHorizontal, CrossPointSettings::SCREEN_MARGIN_MIN + CrossPointSettings::SCREEN_MARGIN_STEP);
  values.marginHorizontal = CrossPointSettings::SCREEN_MARGIN_MAX;
  EXPECT_FALSE(ReaderLayout::press(values, Control::Margin, +1, sizes()));
}

TEST(ReaderLayoutControls, DarknessGoesFromLightToMaximumThoughLightIsStoredLast) {
  ReaderLayoutValues values = someValues();
  values.textDarkness = CrossPointSettings::DARKNESS_LIGHT;
  EXPECT_FALSE(ReaderLayout::press(values, Control::Darkness, -1, sizes()));
  const uint8_t expected[] = {CrossPointSettings::DARKNESS_NORMAL, CrossPointSettings::DARKNESS_DARK,
                              CrossPointSettings::DARKNESS_EXTRA_DARK, CrossPointSettings::DARKNESS_MAXIMUM};
  for (const uint8_t darkness : expected) {
    EXPECT_TRUE(ReaderLayout::press(values, Control::Darkness, +1, sizes()));
    EXPECT_EQ(values.textDarkness, darkness);
  }
  EXPECT_FALSE(ReaderLayout::press(values, Control::Darkness, +1, sizes()));
}

TEST(ReaderLayoutControls, TheWeightStepsFromNormalToItsHeaviestForAFontWithOutlines) {
  const ReaderSizeList outlines = ReaderSizeList::native();
  ReaderLayoutValues values = someValues();
  EXPECT_FALSE(ReaderLayout::press(values, Control::Weight, -1, outlines));
  for (const uint8_t weight : {CrossPointSettings::FONT_WEIGHT_HALF, CrossPointSettings::FONT_WEIGHT_ONE,
                               CrossPointSettings::FONT_WEIGHT_ONE_AND_HALF}) {
    EXPECT_TRUE(ReaderLayout::press(values, Control::Weight, +1, outlines));
    EXPECT_EQ(values.fontWeight, weight);
  }
  EXPECT_FALSE(ReaderLayout::press(values, Control::Weight, +1, outlines));
  EXPECT_TRUE(ReaderLayout::press(values, Control::Weight, -1, outlines));
  EXPECT_EQ(values.fontWeight, CrossPointSettings::FONT_WEIGHT_ONE);
}

TEST(ReaderLayoutControls, AFontOfBitmapsHasNoWeightToStep) {
  ReaderLayoutValues values = someValues();
  values.fontWeight = CrossPointSettings::FONT_WEIGHT_ONE;  // chosen under another font: kept for it
  const uint8_t files[] = {12, 14, 18};
  for (const ReaderSizeList& bitmaps : {ReaderSizeList::builtin(), ReaderSizeList::forFamily(files, 3)}) {
    EXPECT_FALSE(ReaderLayout::press(values, Control::Weight, -1, bitmaps));
    EXPECT_FALSE(ReaderLayout::press(values, Control::Weight, +1, bitmaps));
    EXPECT_EQ(values.fontWeight, CrossPointSettings::FONT_WEIGHT_ONE);
  }
}

TEST(ReaderLayoutControls, EveryWeightHasItsLabel) {
  EXPECT_EQ(fontWeightStepLabel(CrossPointSettings::FONT_WEIGHT_NORMAL), nullptr);
  for (uint8_t i = 0; i < kHeavierFontWeights; ++i) EXPECT_NE(heavierFontWeightLabel(i), nullptr) << int{i};
  EXPECT_EQ(heavierFontWeightLabel(kHeavierFontWeights), nullptr);
}

TEST(ReaderLayoutControls, TheSpacingsRunFromTheirClosestToTheirWidestStep) {
  const struct {
    Control control;
    uint8_t ReaderLayoutValues::* value;
    uint8_t steps;
    const char* (*label)(uint8_t);
  } spacings[] = {{Control::Word, &ReaderLayoutValues::wordSpacing, kWordSpacingSteps, wordSpacingLabel},
                  {Control::Letter, &ReaderLayoutValues::letterSpacing, kLetterSpacingSteps, letterSpacingLabel}};
  for (const auto& spacing : spacings) {
    ReaderLayoutValues values = someValues();
    values.*spacing.value = 0;
    EXPECT_FALSE(ReaderLayout::press(values, spacing.control, -1, sizes()));
    for (uint8_t step = 1; step < spacing.steps; ++step) {
      EXPECT_TRUE(ReaderLayout::press(values, spacing.control, +1, sizes()));
      EXPECT_EQ(values.*spacing.value, step);
      EXPECT_NE(spacing.label(step), nullptr) << int{step};
    }
    EXPECT_FALSE(ReaderLayout::press(values, spacing.control, +1, sizes()));
    EXPECT_TRUE(ReaderLayout::press(values, spacing.control, -1, sizes()));
    EXPECT_EQ(values.*spacing.value, spacing.steps - 2);
  }
}

TEST(ReaderLayoutControls, SwitchesFlipAndAlignmentGoesRound) {
  ReaderLayoutValues values = someValues();
  ReaderLayout::press(values, Control::Paragraph, 0, sizes());
  ReaderLayout::press(values, Control::Hyphenation, 0, sizes());
  ReaderLayout::press(values, Control::BookStyle, 0, sizes());
  EXPECT_TRUE(values.extraParagraphSpacing);
  EXPECT_TRUE(values.hyphenation);
  EXPECT_FALSE(values.embeddedStyle);
  for (uint8_t i = 1; i <= CrossPointSettings::PARAGRAPH_ALIGNMENT_COUNT; ++i) {
    ReaderLayout::press(values, Control::Align, 0, sizes());
    EXPECT_EQ(values.paragraphAlignment, i % CrossPointSettings::PARAGRAPH_ALIGNMENT_COUNT);
  }
}

TEST(ReaderLayoutControls, DarknessAloneLaysNothingOutAgain) {
  const ReaderLayoutValues before = someValues();
  ReaderLayoutValues after = before;
  after.textDarkness = CrossPointSettings::DARKNESS_MAXIMUM;
  EXPECT_FALSE(ReaderLayout::laysOutDifferently(before, after));
  after.marginHorizontal = 20;
  EXPECT_TRUE(ReaderLayout::laysOutDifferently(before, after));
  after = before;
  after.fontWeight = CrossPointSettings::FONT_WEIGHT_HALF;  // its letters are wider
  EXPECT_TRUE(ReaderLayout::laysOutDifferently(before, after));
  after = before;
  after.wordSpacing = before.wordSpacing + 1;
  EXPECT_TRUE(ReaderLayout::laysOutDifferently(before, after));
  after = before;
  after.letterSpacing = before.letterSpacing + 1;
  EXPECT_TRUE(ReaderLayout::laysOutDifferently(before, after));
}

namespace {

ReaderLayoutValues valuesOfSize(const uint8_t size, const uint8_t font) {
  ReaderLayoutValues values = someValues();
  values.fontSize = size;
  values.font = font;
  return values;
}

constexpr uint16_t kSize = ReaderLayoutChange::bitOf(Control::Size);
constexpr uint16_t kFont = ReaderLayoutChange::kFontBit;

// The font of each scope, and one more to choose.
constexpr uint8_t kGlobalFont = 1;
constexpr uint8_t kProfileFont = 2;
constexpr uint8_t kOwnFont = 3;
constexpr uint8_t kOtherFont = 4;

// A book with a font of its own, the tab open on This book. `waits`: the X3 and X4, where a new font waits for the bars
// to close.
struct Tab {
  ReaderLayout::TabState state;
  ReaderLayoutValues global = valuesOfSize(12, kGlobalFont);
  ReaderLayoutValues profile = valuesOfSize(16, kProfileFont);
  bool hasProfile = true;

  explicit Tab(const bool waits) { state.open(LayoutScope::ThisBook, valuesOfSize(14, kOwnFont), kOwnFont, waits, {}); }
  // What the reader does with each change once the bars showing it are painted: the book is drawn in the font that is
  // not held.
  void apply() { state.applied(state.live().values.font); }
  void enter(const LayoutScope scope) {
    while (state.change.scope != scope) state.enterNextScope(hasProfile, global, profile);
  }
  bool fontPressed() const { return (state.change.pressed & kFont) != 0; }
};

constexpr LayoutScope kScopes[] = {LayoutScope::ThisBook, LayoutScope::AllBooks, LayoutScope::Profile};

}  // namespace

TEST(ReaderLayoutTab, WithAProfileTheRoundHasThree) {
  Tab tab(false);
  tab.state.enterNextScope(true, tab.global, tab.profile);
  EXPECT_EQ(tab.state.change.scope, LayoutScope::AllBooks);
  EXPECT_EQ(tab.state.change.values, tab.global);
  tab.state.enterNextScope(true, tab.global, tab.profile);
  EXPECT_EQ(tab.state.change.scope, LayoutScope::Profile);
  EXPECT_EQ(tab.state.change.values, tab.profile);
  tab.state.enterNextScope(true, tab.global, tab.profile);
  EXPECT_EQ(tab.state.change.scope, LayoutScope::ThisBook);
  EXPECT_EQ(tab.state.change.values, tab.profile);
}

TEST(ReaderLayoutTab, WithoutOneTheRoundHasTwo) {
  Tab tab(false);
  tab.state.enterNextScope(false, tab.global, tab.profile);
  EXPECT_EQ(tab.state.change.scope, LayoutScope::AllBooks);
  EXPECT_EQ(tab.state.change.values, tab.global);
  tab.state.enterNextScope(false, tab.global, tab.profile);
  EXPECT_EQ(tab.state.change.scope, LayoutScope::ThisBook);
  EXPECT_EQ(tab.state.change.values, tab.global);
}

TEST(ReaderLayoutTab, APressIsNotedUntilTheScopeChanges) {
  Tab tab(false);
  tab.enter(LayoutScope::AllBooks);
  EXPECT_EQ(tab.state.change.pressed, 0);
  EXPECT_TRUE(tab.state.press(Control::Size, +1, sizes()));
  EXPECT_TRUE(tab.state.press(Control::Hyphenation, +1, sizes()));
  EXPECT_EQ(tab.state.change.pressed, kSize | ReaderLayoutChange::bitOf(Control::Hyphenation));
  tab.enter(LayoutScope::Profile);
  EXPECT_EQ(tab.state.change.pressed, 0);
}

TEST(ReaderLayoutTab, AStepperAtItsEndIsNoPress) {
  Tab tab(false);
  tab.state.change.values.fontSize = sizes().points[0];
  EXPECT_FALSE(tab.state.press(Control::Size, -1, sizes()));
  EXPECT_EQ(tab.state.change.pressed, 0);
}

// Round the fonts to the one the scope has: nothing was chosen. In every scope, on both kinds of board.
TEST(ReaderLayoutTab, TheFontTheScopeHasIsNoPress) {
  for (const bool waits : {false, true}) {
    for (const LayoutScope scope : kScopes) {
      Tab tab(waits);
      tab.enter(scope);
      tab.apply();
      const uint8_t scopes = tab.state.change.values.font;
      tab.state.pressFont(kOtherFont);
      EXPECT_TRUE(tab.fontPressed()) << waits << static_cast<int>(scope);
      tab.state.pressFont(scopes);
      EXPECT_FALSE(tab.fontPressed()) << waits << static_cast<int>(scope);
    }
  }
}

// Where a font goes in at once, the one that did is the scope's from then on.
TEST(ReaderLayoutTab, AFontThatWentInIsTheScopes) {
  for (const LayoutScope scope : kScopes) {
    Tab tab(false);
    tab.enter(scope);
    tab.apply();
    const uint8_t before = tab.state.change.values.font;
    EXPECT_TRUE(tab.state.pressFont(kOtherFont));
    tab.apply();
    EXPECT_FALSE(tab.fontPressed()) << static_cast<int>(scope);
    EXPECT_TRUE(tab.state.pressFont(before));
    EXPECT_TRUE(tab.fontPressed()) << static_cast<int>(scope);
    EXPECT_FALSE(tab.state.fontOwed());
  }
}

// Where a font goes in at once: the one the scope was entered with takes its settings of that time, which the tab
// keeps.
TEST(ReaderLayoutTab, TheFontOfTheEntryIsToldFromAnyOther) {
  for (const LayoutScope scope : kScopes) {
    Tab tab(false);
    tab.enter(scope);
    tab.apply();
    const uint8_t entered = tab.state.change.values.font;
    for (int round = 0; round < 2; ++round) {
      tab.state.pressFont(kOtherFont);
      EXPECT_FALSE(tab.state.change.fontOfEntry) << static_cast<int>(scope);
      tab.apply();
      tab.state.pressFont(entered);
      EXPECT_TRUE(tab.state.change.fontOfEntry) << static_cast<int>(scope);
      tab.apply();
      EXPECT_FALSE(tab.state.change.fontOfEntry) << static_cast<int>(scope);
    }
  }
}

TEST(ReaderLayoutTab, TheEntrysFontSettingsAreKeptUntilTheNextScope) {
  Tab tab(false);
  // The book's own are there from the start: opened on them.
  ASSERT_NE(tab.state.fontAtEntry(), nullptr);
  EXPECT_TRUE(tab.state.fontAtEntry()->has_value());
  tab.enter(LayoutScope::AllBooks);
  EXPECT_FALSE(tab.state.fontAtEntry()->has_value());
  *tab.state.fontAtEntry() = ScopeFont{{-1, "Global"}, 1};
  tab.state.pressFont(kOtherFont);
  tab.apply();
  EXPECT_TRUE(tab.state.fontAtEntry()->has_value());
  tab.enter(LayoutScope::Profile);
  EXPECT_FALSE(tab.state.fontAtEntry()->has_value());
  // Where a font waits it is stored once.
  Tab waiting(true);
  EXPECT_EQ(waiting.state.fontAtEntry(), nullptr);
}

TEST(ReaderLayoutTab, AFontThatWaitsIsNeverReported) {
  for (const LayoutScope scope : kScopes) {
    Tab tab(true);
    tab.enter(scope);
    for (const uint8_t font : {kOtherFont, kGlobalFont, kProfileFont, kOwnFont}) {
      EXPECT_FALSE(tab.state.pressFont(font)) << static_cast<int>(scope) << ", font " << int{font};
    }
  }
}

TEST(ReaderLayoutTab, AFontThatWaitsIsOwedUntilTheScopesIsBack) {
  Tab tab(true);
  EXPECT_FALSE(tab.state.fontOwed());
  tab.state.pressFont(kOtherFont);
  EXPECT_TRUE(tab.state.fontOwed());
  EXPECT_TRUE(tab.state.owedAtClose());
  EXPECT_TRUE(tab.state.live().fontHeld);
  EXPECT_EQ(tab.state.live().values.font, kOwnFont);
  EXPECT_EQ(tab.state.live().toStore(), 0);
  tab.state.pressFont(kOwnFont);
  EXPECT_FALSE(tab.state.fontOwed());
  EXPECT_FALSE(tab.state.owedAtClose());
  EXPECT_FALSE(tab.state.live().fontHeld);
}

// The font the book is held in, chosen for all books or for the profile: theirs once the bars close, and not before.
TEST(ReaderLayoutTab, TheHeldFontChosenForAnotherScopeIsOwed) {
  for (const LayoutScope scope : {LayoutScope::AllBooks, LayoutScope::Profile}) {
    Tab tab(true);
    tab.enter(scope);
    tab.apply();
    tab.state.pressFont(kOwnFont);
    EXPECT_TRUE(tab.state.fontOwed());
    EXPECT_TRUE(tab.state.owedAtClose());
    EXPECT_EQ(tab.state.live().toStore(), 0);
    EXPECT_EQ(tab.state.change.toStore(), kFont);
    // Passed by, it goes nowhere.
    tab.state.pressFont(kOtherFont);
    EXPECT_EQ(tab.state.live().toStore(), 0);
  }
}

// Two presses while the bars are being painted: the scope went in with the font held, and the font that was pressed is
// not on show any more. The book is still to be given the scope's.
TEST(ReaderLayoutTab, AScopeThatWentInWithTheFontHeldIsSettledAtTheClose) {
  Tab tab(true);
  tab.global.font = kOwnFont;
  tab.enter(LayoutScope::AllBooks);
  tab.state.pressFont(kOtherFont);
  tab.apply();
  tab.state.pressFont(kOwnFont);
  EXPECT_FALSE(tab.state.fontOwed());
  EXPECT_TRUE(tab.state.owedAtClose());
  tab.state.press(Control::Size, +1, sizes());
  tab.apply();
  EXPECT_FALSE(tab.state.owedAtClose());
}

// The values on show become the book's, a font that waits for the bars to close among them.
TEST(ReaderLayoutTab, AWaitingFontPressedForAllBooksBecomesTheBooksWithTheScope) {
  Tab tab(true);
  tab.hasProfile = false;
  tab.enter(LayoutScope::AllBooks);
  tab.state.press(Control::Size, +1, sizes());
  tab.state.pressFont(kOtherFont);
  tab.enter(LayoutScope::ThisBook);
  EXPECT_EQ(tab.state.change.values.font, kOtherFont);
  EXPECT_EQ(tab.state.change.pressed, kFont);
  EXPECT_FALSE(tab.state.change.fontOfBase);
  // Round to the one the book has.
  tab.state.pressFont(kOwnFont);
  EXPECT_EQ(tab.state.change.pressed, 0);
  EXPECT_FALSE(tab.state.change.fontOfBase);
}

TEST(ReaderLayoutTab, AWaitingFontNobodyPressedIsThatOfTheScopeBefore) {
  Tab tab(true);
  tab.hasProfile = false;
  tab.enter(LayoutScope::AllBooks);
  tab.apply();
  tab.enter(LayoutScope::ThisBook);
  EXPECT_TRUE(tab.state.change.fontOfBase);
  EXPECT_EQ(tab.state.change.pressed, 0);
  tab.state.pressFont(kOtherFont);
  EXPECT_FALSE(tab.state.change.fontOfBase);
  EXPECT_TRUE(tab.fontPressed());
  tab.state.pressFont(kGlobalFont);
  EXPECT_TRUE(tab.state.change.fontOfBase);
  EXPECT_FALSE(tab.fontPressed());
  // The one it is held in is a choice here.
  tab.state.pressFont(kOwnFont);
  EXPECT_TRUE(tab.fontPressed());
  EXPECT_TRUE(tab.state.owedAtClose());
  tab.enter(LayoutScope::AllBooks);
  EXPECT_FALSE(tab.state.change.fontOfBase);
}

TEST(ReaderLayoutTab, AFontTheBookIsDrawnInIsItsOwnWithTheScope) {
  Tab tab(false);
  tab.enter(LayoutScope::Profile);
  tab.apply();
  tab.enter(LayoutScope::ThisBook);
  EXPECT_EQ(tab.state.change.values.font, kProfileFont);
  EXPECT_FALSE(tab.state.change.fontOfBase);
}

// A change that waits for the bars to be painted, and the scope pressed meanwhile.
TEST(ReaderLayoutTab, WhatTheNextScopeStartsFromGoesInFirst) {
  Tab tab(true);
  EXPECT_FALSE(tab.state.appliesBeforeNextScope(true));
  tab.state.press(Control::Size, +1, sizes());
  EXPECT_FALSE(tab.state.appliesBeforeNextScope(true));  // the book's own go with the scope
  // Pressed for all books: the tab forgets it.
  tab.enter(LayoutScope::AllBooks);
  EXPECT_FALSE(tab.state.appliesBeforeNextScope(true));
  tab.state.pressFont(kOtherFont);
  EXPECT_FALSE(tab.state.appliesBeforeNextScope(true));
  tab.state.press(Control::Size, +1, sizes());
  EXPECT_TRUE(tab.state.appliesBeforeNextScope(true));
  // This book comes next and takes what the book has now, all of which the tab does not show.
  tab.enter(LayoutScope::Profile);
  EXPECT_TRUE(tab.state.appliesBeforeNextScope(true));
  Tab without(true);
  without.enter(LayoutScope::AllBooks);
  EXPECT_TRUE(without.state.appliesBeforeNextScope(false));
}

TEST(ReaderLayoutTab, AProfileThatCouldNotBeWrittenIsShownAsItIs) {
  Tab tab(false);
  tab.enter(LayoutScope::Profile);
  tab.apply();
  tab.state.press(Control::Size, +1, sizes());
  tab.state.pressFont(kOtherFont);
  tab.state.applied(kProfileFont);
  tab.state.refused(tab.profile);
  EXPECT_EQ(tab.state.change.values, tab.profile);
  EXPECT_EQ(tab.state.change.pressed, 0);
  EXPECT_EQ(tab.state.change.scope, LayoutScope::Profile);
  // Its font is the scope's again.
  tab.state.pressFont(kOtherFont);
  EXPECT_TRUE(tab.fontPressed());
  tab.state.pressFont(kProfileFont);
  EXPECT_FALSE(tab.fontPressed());

  // Refused later, with another font in the profile: that is the scope's, and the one of the entry is still told.
  tab.state.pressFont(kOtherFont);
  tab.apply();
  ReaderLayoutValues stored = tab.profile;
  stored.font = kOtherFont;
  tab.state.pressFont(kGlobalFont);
  tab.state.applied(kOtherFont);
  tab.state.refused(stored);
  EXPECT_EQ(tab.state.change.values.font, kOtherFont);
  EXPECT_FALSE(tab.state.change.fontOfEntry);
  tab.state.pressFont(kProfileFont);
  EXPECT_TRUE(tab.fontPressed());
  EXPECT_TRUE(tab.state.change.fontOfEntry);
}
