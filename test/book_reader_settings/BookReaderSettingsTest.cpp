// BookReaderSettings: the order an open book's values are resolved in, the book's own before the global setting.
#include <gtest/gtest.h>

#include <cstdio>

#include "BookReaderSettings.h"
#include "CrossPointSettings.h"

// The real settings type, without the code that loads it.
CrossPointSettings CrossPointSettings::instance;

namespace {

using Field = BookReaderOverrides::Field;

// Gives the global setting behind `field` the value `value`.
void setGlobal(const Field field, const uint8_t value) {
  switch (field) {
    case Field::EmbeddedStyle:
      SETTINGS.embeddedStyle = value;
      return;
    case Field::ImageRendering:
      SETTINGS.imageRendering = value;
      return;
    case Field::FontFamily:
      SETTINGS.fontFamily = value;
      return;
    case Field::FontSize:
      SETTINGS.fontPointSize = value;
      return;
    case Field::BionicReading:
      SETTINGS.bionicReading = value;
      return;
    case Field::ParagraphAlignment:
      SETTINGS.paragraphAlignment = value;
      return;
    case Field::TextAntiAliasing:
      SETTINGS.textAntiAliasing = value;
      return;
    case Field::Hyphenation:
      SETTINGS.hyphenationEnabled = value;
      return;
    case Field::FontSizeNormalization:
      SETTINGS.fontSizeNormalization = value;
      return;
    case Field::GuideDots:
      SETTINGS.guideDots = value;
      return;
    case Field::InlineFootnotePreviews:
      SETTINGS.inlineFootnotePreviews = value;
      return;
    case Field::LineSpacing:
      SETTINGS.lineSpacing = value;
      return;
    case Field::VerticalText:
      SETTINGS.verticalText = value;
      return;
    case Field::PublisherFonts:
      SETTINGS.publisherFonts = value;
      return;
    case Field::MarginHorizontal:
      SETTINGS.screenMarginHorizontal = value;
      return;
    case Field::ExtraParagraphSpacing:
      SETTINGS.extraParagraphSpacing = value;
      return;
    case Field::TextDarkness:
      SETTINGS.textDarkness = value;
      return;
    case Field::Profile:  // a choice of the book's, with no setting behind it
    case Field::Count:
      return;
  }
}

// A value of its own the field can have: 1 is one of every field but the size, a point size, and the margin, in pixels.
int ownValueOf(const Field field) {
  if (field == Field::FontSize) return CrossPointSettings::DEFAULT_FONT_POINT_SIZE;
  if (field == Field::MarginHorizontal) return CrossPointSettings::SCREEN_MARGIN_MIN + 5;
  return 1;
}

// A global value unlike ownValueOf(), and unlike the field's number, so a field read from another's setting shows.
uint8_t globalValueOf(const uint8_t field) { return static_cast<uint8_t>(50 + field); }

class BookReaderSettingsTest : public ::testing::Test {
 protected:
  void SetUp() override {
    for (uint8_t i = 0; i < BookReaderOverrides::kFieldCount; ++i) {
      setGlobal(static_cast<Field>(i), globalValueOf(i));
    }
    SETTINGS.sdFontFamilyName[0] = '\0';
  }
};

TEST_F(BookReaderSettingsTest, ABookWithoutValuesOfItsOwnIsReadWithTheGlobalSettings) {
  const BookReaderSettings settings;
  for (uint8_t i = 0; i < BookReaderOverrides::kFieldCount; ++i) {
    const auto field = static_cast<Field>(i);
    if (field == Field::Profile) continue;
    EXPECT_EQ(globalReaderValue(field), globalValueOf(i)) << "field " << int{i};
    EXPECT_EQ(settings.base(field), globalValueOf(i)) << "field " << int{i};
    EXPECT_EQ(settings.value(field), globalValueOf(i)) << "field " << int{i};
  }
}

TEST_F(BookReaderSettingsTest, ABooksOwnValueBeatsTheGlobalSettingAndLeavesTheBase) {
  for (uint8_t i = 0; i < BookReaderOverrides::kFieldCount; ++i) {
    const auto field = static_cast<Field>(i);
    if (field == Field::Profile) continue;
    BookReaderSettings settings;
    settings.own.setFromStored(field, ownValueOf(field), BookReaderOverrides::current());
    EXPECT_EQ(settings.value(field), ownValueOf(field)) << "field " << int{i};
    EXPECT_EQ(settings.base(field), globalValueOf(i)) << "field " << int{i};
  }
}

TEST_F(BookReaderSettingsTest, TheProfileIsAChoiceAndNotAValueTheBookIsReadWith) {
  BookReaderSettings settings;
  settings.own.profileOverride = 3;
  EXPECT_EQ(globalReaderValue(Field::Profile), -1);
  EXPECT_EQ(settings.base(Field::Profile), -1);
  EXPECT_EQ(settings.value(Field::Profile), -1);
}

TEST_F(BookReaderSettingsTest, AnOwnValueOfZeroIsAValue) {
  BookReaderSettings settings;
  settings.own.hyphenationOverride = 0;
  EXPECT_EQ(settings.value(Field::Hyphenation), 0);
}

TEST_F(BookReaderSettingsTest, AGlobalSettingChangedLaterShowsInTheBase) {
  const BookReaderSettings settings;
  for (uint8_t i = 0; i < BookReaderOverrides::kFieldCount; ++i) {
    const auto field = static_cast<Field>(i);
    if (field == Field::Profile) continue;
    setGlobal(field, static_cast<uint8_t>(globalValueOf(i) + 20));
    EXPECT_EQ(settings.base(field), globalValueOf(i) + 20) << "field " << int{i};
    EXPECT_EQ(settings.value(field), globalValueOf(i) + 20) << "field " << int{i};
  }
}

TEST_F(BookReaderSettingsTest, AFamilyOrACardFontIsAFontOfTheBooksOwn) {
  EXPECT_FALSE(BookReaderSettings{}.hasOwnFont());

  BookReaderSettings builtIn;
  builtIn.own.fontFamilyOverride = 0;
  EXPECT_TRUE(builtIn.hasOwnFont());

  BookReaderSettings card;
  card.own.sdFontFamilyOverride = "Literata";
  EXPECT_TRUE(card.hasOwnFont());
}

TEST_F(BookReaderSettingsTest, PublisherFontsAloneIsNotAFontOfTheBooksOwn) {
  BookReaderSettings settings;
  settings.own.publisherFontsOverride = CrossPointSettings::PUBLISHER_FONTS_ALL;
  EXPECT_FALSE(settings.hasOwnFont());
}

TEST_F(BookReaderSettingsTest, TheBaseFontIsTheGlobalOneUnderABooksOwnFont) {
  snprintf(SETTINGS.sdFontFamilyName, sizeof(SETTINGS.sdFontFamilyName), "%s", "Bitter");
  SETTINGS.fontFamily = CrossPointSettings::NOTOSANS;
  BookReaderSettings settings;
  settings.own.sdFontFamilyOverride = "Literata";
  EXPECT_STREQ(settings.baseSdFontFamily(), "Bitter");
  EXPECT_EQ(settings.baseFontFamily(), CrossPointSettings::NOTOSANS);
}

TEST_F(BookReaderSettingsTest, WithoutAGlobalCardFontTheBaseFontIsTheBuiltInFamily) {
  SETTINGS.fontFamily = CrossPointSettings::SERIF;
  const BookReaderSettings settings;
  EXPECT_STREQ(settings.baseSdFontFamily(), "");
  EXPECT_EQ(settings.baseFontFamily(), CrossPointSettings::SERIF);
}

}  // namespace
