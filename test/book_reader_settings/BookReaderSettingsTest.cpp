// BookReaderSettings: the order an open book's values are resolved in (the book's own, its reading profile's, the
// global setting), and when two sets of them lay a page out alike. Profiles go through the real file, in a folder of
// each test's own.
#include <gtest/gtest.h>

#include <cstdio>
#include <filesystem>
#include <string>

#include "BookReaderSettings.h"
#include "CrossPointSettings.h"
#include "ReadingProfiles.h"

namespace fs = std::filesystem;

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
    case Field::FontWeight:
      SETTINGS.fontWeight = value;
      return;
    case Field::WordSpacing:
      SETTINGS.wordSpacing = value;
      return;
    case Field::CharacterSpacing:
      SETTINGS.characterSpacing = value;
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

// A profile value unlike ownValueOf() and globalValueOf(), and one the field can have.
int profileValueOf(const Field field) {
  if (field == Field::FontSize) return CrossPointSettings::DEFAULT_FONT_POINT_SIZE + 2;
  if (field == Field::MarginHorizontal) return CrossPointSettings::SCREEN_MARGIN_MIN + 10;
  return 0;
}

BookReaderOverrides only(const Field field, const int value) {
  BookReaderOverrides values;
  values.setFromStored(field, value, BookReaderOverrides::current());
  return values;
}

BookReaderOverrides cardFont(const char* name) {
  BookReaderOverrides values;
  values.setSdFontFamilyFromStored(name);
  return values;
}

void setGlobalCardFont(const char* name) {
  snprintf(SETTINGS.sdFontFamilyName, sizeof(SETTINGS.sdFontFamilyName), "%s", name);
}

bool onCard(const char*) { return true; }
bool notOnCard(const char*) { return false; }

// Adds a profile holding `values`, the default for `type`, and returns its id.
int8_t addDefault(const ReadingProfile::DefaultFor& condition, const BookReaderOverrides& values) {
  ReadingProfiles profiles = ReadingProfiles::load();
  uint8_t id = 0;
  EXPECT_EQ(profiles.add("Default", values, id), ReadingProfiles::Change::Ok);
  ReadingProfile changed = *profiles.find(id);
  changed.defaultFor = condition;
  EXPECT_EQ(profiles.update(changed), ReadingProfiles::Change::Ok);
  return static_cast<int8_t>(id);
}

int8_t addDefault(const ReadingProfile::DefaultFor::FileType type, const BookReaderOverrides& values) {
  return addDefault(ReadingProfile::DefaultFor{type, "", false}, values);
}

BookReaderOverrides picking(const int8_t choice) {
  BookReaderOverrides own;
  own.profileOverride = choice;
  return own;
}

// The settings of a book that names a profile holding `values`, and has `own` values beside that.
BookReaderSettings withProfile(const BookReaderOverrides& values, BookReaderOverrides own = {},
                               bool (*familyOnCard)(const char*) = onCard) {
  ReadingProfiles profiles = ReadingProfiles::load();
  uint8_t id = 0;
  EXPECT_EQ(profiles.add("Profile", values, id), ReadingProfiles::Change::Ok);
  own.profileOverride = static_cast<int8_t>(id);
  return resolveBookReaderSettings(own, profiles, {}, familyOnCard);
}

BookReaderSettings ownOnly(const BookReaderOverrides& own) {
  BookReaderSettings settings;
  settings.own = own;
  return settings;
}

class BookReaderSettingsTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ReadingProfiles::forgetDefaults();
    previous_ = fs::current_path();
    const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
    work_ = fs::path(BOOK_READER_SETTINGS_TEST_ROOT) / info->name();
    fs::remove_all(work_);
    fs::create_directories(work_ / "card");
    fs::current_path(work_);
    for (uint8_t i = 0; i < BookReaderOverrides::kFieldCount; ++i) {
      setGlobal(static_cast<Field>(i), globalValueOf(i));
    }
    SETTINGS.sdFontFamilyName[0] = '\0';
  }
  void TearDown() override {
    fs::current_path(previous_);
    fs::remove_all(work_);
  }

 private:
  fs::path previous_;
  fs::path work_;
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

TEST_F(BookReaderSettingsTest, AProfilesValueBeatsTheGlobalSetting) {
  for (uint8_t i = 0; i < BookReaderOverrides::kFieldCount; ++i) {
    const auto field = static_cast<Field>(i);
    if (field == Field::Profile) continue;
    fs::remove("card/profiles.bin");
    const BookReaderSettings settings = withProfile(only(field, profileValueOf(field)));
    EXPECT_EQ(settings.base(field), profileValueOf(field)) << "field " << int{i};
    EXPECT_EQ(settings.value(field), profileValueOf(field)) << "field " << int{i};
  }
}

TEST_F(BookReaderSettingsTest, ABooksOwnValueBeatsItsProfileAndLeavesTheBase) {
  for (uint8_t i = 0; i < BookReaderOverrides::kFieldCount; ++i) {
    const auto field = static_cast<Field>(i);
    if (field == Field::Profile) continue;
    fs::remove("card/profiles.bin");
    const BookReaderSettings settings = withProfile(only(field, profileValueOf(field)), only(field, ownValueOf(field)));
    EXPECT_EQ(settings.value(field), ownValueOf(field)) << "field " << int{i};
    EXPECT_EQ(settings.base(field), profileValueOf(field)) << "field " << int{i};
  }
}

TEST_F(BookReaderSettingsTest, WhatAProfileDoesNotSetFollowsTheGlobalSettingAlsoWhenItChangesLater) {
  const BookReaderSettings settings = withProfile(BookReaderOverrides{});
  EXPECT_NE(settings.profileId, 0);
  for (uint8_t i = 0; i < BookReaderOverrides::kFieldCount; ++i) {
    const auto field = static_cast<Field>(i);
    if (field == Field::Profile) continue;
    EXPECT_EQ(settings.value(field), globalValueOf(i)) << "field " << int{i};
    setGlobal(field, static_cast<uint8_t>(globalValueOf(i) + 20));
    EXPECT_EQ(settings.base(field), globalValueOf(i) + 20) << "field " << int{i};
  }
}

TEST_F(BookReaderSettingsTest, TheProfileInEffectIsNamedByItsIdAndNotByAValue) {
  const BookReaderSettings settings = withProfile(only(Field::Hyphenation, 0));
  EXPECT_EQ(settings.profileId, settings.own.profileOverride);
  EXPECT_EQ(settings.base(Field::Profile), -1);
  EXPECT_EQ(settings.value(Field::Profile), -1);
}

TEST_F(BookReaderSettingsTest, NothingPickedAndNoneGiveNoProfile) {
  ReadingProfiles profiles = ReadingProfiles::load();
  uint8_t id = 0;
  ASSERT_EQ(profiles.add("Profile", only(Field::Hyphenation, 0), id), ReadingProfiles::Change::Ok);
  for (const int8_t picked : {int8_t{-1}, int8_t{0}}) {
    BookReaderOverrides own;
    own.profileOverride = picked;
    const BookReaderSettings settings = resolveBookReaderSettings(own, profiles, {}, onCard);
    EXPECT_EQ(settings.profileId, 0) << int{picked};
    EXPECT_EQ(settings.own.profileOverride, picked);
    EXPECT_EQ(settings.value(Field::Hyphenation), globalValueOf(static_cast<uint8_t>(Field::Hyphenation)));
  }
}

TEST_F(BookReaderSettingsTest, AnIdThatDoesNotExistGivesNoProfileAndTheBookKeepsNamingIt) {
  BookReaderOverrides own;
  own.profileOverride = 9;
  const BookReaderSettings settings = resolveBookReaderSettings(own, ReadingProfiles::load(), {}, onCard);
  EXPECT_EQ(settings.profileId, 0);
  EXPECT_EQ(settings.own.profileOverride, 9);
  EXPECT_EQ(settings.value(Field::Hyphenation), globalValueOf(static_cast<uint8_t>(Field::Hyphenation)));
}

TEST_F(BookReaderSettingsTest, AProfilesBuiltInFamilyHidesTheGlobalCardFont) {
  setGlobalCardFont("Bitter");
  SETTINGS.fontFamily = CrossPointSettings::NOTOSANS;
  const BookReaderSettings settings = withProfile(only(Field::FontFamily, CrossPointSettings::SERIF));
  EXPECT_STREQ(settings.baseSdFontFamily(), "");
  EXPECT_EQ(settings.baseFontFamily(), CrossPointSettings::SERIF);
  EXPECT_FALSE(settings.hasOwnFont());
}

TEST_F(BookReaderSettingsTest, AProfilesCardFontHidesTheGlobalBuiltInFamily) {
  SETTINGS.fontFamily = CrossPointSettings::NOTOSANS;
  const BookReaderSettings settings = withProfile(cardFont("Literata"));
  EXPECT_STREQ(settings.baseSdFontFamily(), "Literata");
  // Still there for when the card font cannot be loaded.
  EXPECT_EQ(settings.baseFontFamily(), CrossPointSettings::NOTOSANS);
  EXPECT_FALSE(settings.hasOwnFont());
}

TEST_F(BookReaderSettingsTest, ACardFontThatIsNotOnTheCardCountsAsUnsetAndTheProfileKeepsItsName) {
  setGlobalCardFont("Bitter");
  ReadingProfiles profiles = ReadingProfiles::load();
  uint8_t id = 0;
  ASSERT_EQ(profiles.add("Profile", cardFont("Literata"), id), ReadingProfiles::Change::Ok);
  BookReaderOverrides own;
  own.profileOverride = static_cast<int8_t>(id);
  const BookReaderSettings settings = resolveBookReaderSettings(own, profiles, {}, notOnCard);
  EXPECT_EQ(settings.profileId, id);
  EXPECT_STREQ(settings.baseSdFontFamily(), "Bitter");
  ASSERT_NE(profiles.find(id), nullptr);
  EXPECT_EQ(profiles.find(id)->values.sdFontFamilyOverride, "Literata");
  // With nobody to ask, nothing is dropped.
  EXPECT_STREQ(resolveBookReaderSettings(own, profiles, {}, nullptr).baseSdFontFamily(), "Literata");
}

TEST_F(BookReaderSettingsTest, TheProfilesValuesOutliveTheProfiles) {
  const BookReaderSettings settings = withProfile(cardFont("A family name too long to sit in the string itself"));
  EXPECT_STREQ(settings.baseSdFontFamily(), "A family name too long to sit in the string itself");
}

TEST_F(BookReaderSettingsTest, AValueThatChangesTheLayoutTellsTwoSettingsApart) {
  for (uint8_t i = 0; i < BookReaderOverrides::kFieldCount; ++i) {
    const auto field = static_cast<Field>(i);
    if (field == Field::Profile) continue;
    const BookReaderSettings plain;
    const BookReaderSettings changed = ownOnly(only(field, ownValueOf(field)));
    const bool drawnOnly = field == Field::GuideDots || field == Field::TextDarkness;
    EXPECT_EQ(sameLayout(plain, changed), drawnOnly) << "field " << int{i};
    EXPECT_EQ(sameLayout(changed, plain), drawnOnly) << "field " << int{i};
  }
}

TEST_F(BookReaderSettingsTest, AnOwnValueEqualToTheBaseLaysOutTheSame) {
  for (uint8_t i = 0; i < BookReaderOverrides::kFieldCount; ++i) {
    const auto field = static_cast<Field>(i);
    // A family of the book's own is another font even when it names the base's (the next tests).
    if (field == Field::Profile || field == Field::FontFamily) continue;
    setGlobal(field, static_cast<uint8_t>(ownValueOf(field)));
    EXPECT_TRUE(sameLayout(BookReaderSettings{}, ownOnly(only(field, ownValueOf(field))))) << "field " << int{i};
  }
}

TEST_F(BookReaderSettingsTest, AProfileLaysOutAsTheSameValuesOfTheBooksOwn) {
  for (uint8_t i = 0; i < BookReaderOverrides::kFieldCount; ++i) {
    const auto field = static_cast<Field>(i);
    if (field == Field::Profile || field == Field::FontFamily) continue;
    fs::remove("card/profiles.bin");
    const BookReaderSettings profile = withProfile(only(field, profileValueOf(field)));
    EXPECT_TRUE(sameLayout(profile, ownOnly(only(field, profileValueOf(field))))) << "field " << int{i};
    const bool drawnOnly = field == Field::GuideDots || field == Field::TextDarkness;
    EXPECT_EQ(sameLayout(profile, BookReaderSettings{}), drawnOnly) << "field " << int{i};
  }
}

TEST_F(BookReaderSettingsTest, ImagesInBlackAndWhiteLayOutAsImagesShown) {
  const auto images = [](const int mode) { return ownOnly(only(Field::ImageRendering, mode)); };
  EXPECT_TRUE(sameLayout(images(CrossPointSettings::IMAGES_DISPLAY), images(CrossPointSettings::IMAGES_DISPLAY_BW)));
  EXPECT_FALSE(sameLayout(images(CrossPointSettings::IMAGES_DISPLAY), images(CrossPointSettings::IMAGES_PLACEHOLDER)));
}

TEST_F(BookReaderSettingsTest, AFontOfTheBooksOwnIsAnotherLayoutThanTheSameFontFromTheBase) {
  SETTINGS.fontFamily = CrossPointSettings::SERIF;
  EXPECT_FALSE(sameLayout(BookReaderSettings{}, ownOnly(only(Field::FontFamily, CrossPointSettings::SERIF))));
  setGlobalCardFont("Bitter");
  EXPECT_FALSE(sameLayout(BookReaderSettings{}, ownOnly(cardFont("Bitter"))));
}

TEST_F(BookReaderSettingsTest, TheBaseFontTellsTwoSettingsApartWhereItCanBeDrawn) {
  SETTINGS.fontFamily = CrossPointSettings::SERIF;
  setGlobalCardFont("Bitter");
  const BookReaderSettings global;
  EXPECT_TRUE(sameLayout(global, withProfile(cardFont("Bitter"))));
  fs::remove("card/profiles.bin");
  EXPECT_FALSE(sameLayout(global, withProfile(cardFont("Literata"))));
  fs::remove("card/profiles.bin");
  EXPECT_FALSE(sameLayout(global, withProfile(only(Field::FontFamily, CrossPointSettings::SERIF))));
  // Under the book's own card font too: the base's draws when that one cannot be loaded.
  fs::remove("card/profiles.bin");
  EXPECT_FALSE(sameLayout(ownOnly(cardFont("Lora")), withProfile(cardFont("Literata"), cardFont("Lora"))));
  // Never under a built-in family of the book's own.
  const BookReaderOverrides ownFamily = only(Field::FontFamily, CrossPointSettings::NOTOSANS);
  fs::remove("card/profiles.bin");
  EXPECT_TRUE(sameLayout(ownOnly(ownFamily), withProfile(cardFont("Literata"), ownFamily)));
}

TEST_F(BookReaderSettingsTest, TheBooksOwnCardFontIsComparedByName) {
  EXPECT_TRUE(sameLayout(ownOnly(cardFont("Lora")), ownOnly(cardFont("Lora"))));
  EXPECT_FALSE(sameLayout(ownOnly(cardFont("Lora")), ownOnly(cardFont("Literata"))));
}

TEST_F(BookReaderSettingsTest, TheSettingsNameTheProfileInEffect) {
  EXPECT_EQ(withProfile(only(Field::FontSize, 16)).profileName, "Profile");
  EXPECT_EQ(ownOnly(only(Field::FontSize, 16)).profileName, "");
  BookReaderOverrides gone;
  gone.profileOverride = 99;
  EXPECT_EQ(resolveBookReaderSettings(gone, ReadingProfiles::load(), {}, onCard).profileName, "");
}

TEST_F(BookReaderSettingsTest, AGlobalValueIsSetWhereItIsRead) {
  for (uint8_t i = 0; i < BookReaderOverrides::kFieldCount; ++i) {
    const auto field = static_cast<Field>(i);
    if (field == Field::Profile) continue;
    for (uint8_t other = 0; other < BookReaderOverrides::kFieldCount; ++other) {
      setGlobal(static_cast<Field>(other), globalValueOf(other));
    }
    setGlobalReaderValues(only(field, ownValueOf(field)));
    for (uint8_t other = 0; other < BookReaderOverrides::kFieldCount; ++other) {
      if (static_cast<Field>(other) == Field::Profile) continue;
      EXPECT_EQ(globalReaderValue(static_cast<Field>(other)), other == i ? ownValueOf(field) : globalValueOf(other))
          << "field " << int{i} << ", read " << int{other};
    }
  }
}

TEST_F(BookReaderSettingsTest, AGlobalCardFontAndABuiltInOneReplaceEachOther) {
  setGlobalReaderValues(cardFont("Card"));
  EXPECT_STREQ(SETTINGS.sdFontFamilyName, "Card");
  setGlobalReaderValues(only(Field::LineSpacing, 1));
  EXPECT_STREQ(SETTINGS.sdFontFamilyName, "Card");
  setGlobalReaderValues(only(Field::FontFamily, 1));
  EXPECT_STREQ(SETTINGS.sdFontFamilyName, "");
  EXPECT_EQ(SETTINGS.fontFamily, 1);
}

}  // namespace

namespace {
using FileType = ReadingProfile::DefaultFor::FileType;
const BookTraits kMarkdown{BookFormat::Markdown};
const BookTraits kEpub{BookFormat::Epub};
}  // namespace

TEST_F(BookReaderSettingsTest, ABookWithNothingPickedTakesTheDefaultForItsFileType) {
  const int8_t id = addDefault(FileType::Markdown, only(Field::LineSpacing, 0));
  const ReadingProfiles profiles = ReadingProfiles::load();

  const BookReaderSettings markdown = resolveBookReaderSettings(picking(-1), profiles, kMarkdown, onCard);
  EXPECT_EQ(markdown.profileId, id);
  EXPECT_EQ(markdown.profileName, "Default");
  EXPECT_EQ(markdown.value(Field::LineSpacing), 0);
  EXPECT_EQ(markdown.own.profileOverride, -1) << "the default is not picked for the book";
  EXPECT_EQ(markdown.traits.format, BookFormat::Markdown);

  const BookReaderSettings epub = resolveBookReaderSettings(picking(-1), profiles, kEpub, onCard);
  EXPECT_EQ(epub.profileId, 0);
  EXPECT_EQ(epub.profile, BookReaderOverrides{});

  EXPECT_EQ(resolveBookReaderSettings(picking(0), profiles, kMarkdown, onCard).profileId, 0) << "None";
}

TEST_F(BookReaderSettingsTest, APickedProfileBeatsTheDefaultAndOneThatIsGoneLeavesIt) {
  const int8_t fallback = addDefault(FileType::Markdown, only(Field::LineSpacing, 0));
  ReadingProfiles profiles = ReadingProfiles::load();
  uint8_t picked = 0;
  ASSERT_EQ(profiles.add("Picked", only(Field::LineSpacing, 1), picked), ReadingProfiles::Change::Ok);
  const auto choice = static_cast<int8_t>(picked);

  EXPECT_EQ(resolveBookReaderSettings(picking(choice), profiles, kMarkdown, onCard).profileId, picked);
  ASSERT_EQ(profiles.remove(picked), ReadingProfiles::Change::Ok);
  const BookReaderSettings settings = resolveBookReaderSettings(picking(choice), profiles, kMarkdown, onCard);
  EXPECT_EQ(settings.profileId, fallback);
  EXPECT_EQ(settings.own.profileOverride, choice);
}

TEST_F(BookReaderSettingsTest, ADefaultForALanguageIsForItsBooksWithNothingPicked) {
  const int8_t chinese = addDefault({FileType::Any, "zh", false}, only(Field::LineSpacing, 0));
  const int8_t columns = addDefault({FileType::Any, "zh", true}, only(Field::VerticalText, 1));
  const BookTraits book{BookFormat::Epub, "zh-Hant", true};

  const BookReaderSettings settings = readBookReaderSettings(picking(-1), book, onCard);
  EXPECT_EQ(settings.profileId, columns);
  EXPECT_EQ(settings.traits.language, "zh-Hant");
  EXPECT_TRUE(settings.traits.rightToLeft);
  EXPECT_EQ(readBookReaderSettings(picking(-1), {BookFormat::Epub, "zh-Hant", false}, onCard).profileId, chinese);
  EXPECT_EQ(readBookReaderSettings(picking(chinese), book, onCard).profileId, chinese) << "picked";

  const BookReaderSettings none = readBookReaderSettings(picking(0), book, onCard);
  EXPECT_EQ(none.profileId, 0);
  EXPECT_EQ(none.traits.language, "zh-Hant") << "for the default, should the book go back to Automatic";
  EXPECT_TRUE(none.traits.rightToLeft);

  for (const BookTraits& other : {BookTraits{BookFormat::Epub, "ja", true}, BookTraits{BookFormat::Epub}}) {
    const BookReaderSettings without = readBookReaderSettings(picking(-1), other, onCard);
    EXPECT_EQ(without.profileId, 0) << other.language;
    EXPECT_TRUE(sameLayout(without, ownOnly({}))) << other.language;
  }
}

TEST_F(BookReaderSettingsTest, AProfileAwaitsTheLanguageOnlyWhereItIsPendingAndCouldDecide) {
  const int8_t txt = addDefault(FileType::Txt, only(Field::LineSpacing, 0));
  addDefault({FileType::Epub, "zh", false}, only(Field::EmbeddedStyle, 1));
  BookTraits pending = kEpub;
  pending.languagePending = true;

  EXPECT_TRUE(readBookReaderSettings(picking(-1), pending, onCard).profileAwaitsLanguage);
  EXPECT_FALSE(readBookReaderSettings(picking(0), pending, onCard).profileAwaitsLanguage) << "None";
  EXPECT_FALSE(readBookReaderSettings(picking(txt), pending, onCard).profileAwaitsLanguage) << "a profile picked";
  EXPECT_FALSE(withoutProfile(readBookReaderSettings(picking(-1), pending, onCard)).profileAwaitsLanguage);

  EXPECT_FALSE(readBookReaderSettings(picking(-1), {BookFormat::Epub, "zh", false}, onCard).profileAwaitsLanguage);
  EXPECT_FALSE(readBookReaderSettings(picking(-1), kEpub, onCard).profileAwaitsLanguage) << "known to have none";

  pending.format = BookFormat::Txt;
  const BookReaderSettings plain = readBookReaderSettings(picking(-1), pending, onCard);
  EXPECT_FALSE(plain.profileAwaitsLanguage) << "no default for a language could take a TXT";
  EXPECT_EQ(plain.profileId, txt);
}

TEST_F(BookReaderSettingsTest, TheDefaultForTheTypeAloneStandsInWhileTheLanguageIsPending) {
  const int8_t epub = addDefault(FileType::Epub, only(Field::LineSpacing, 0));
  const int8_t chinese = addDefault({FileType::Epub, "zh", false}, only(Field::LineSpacing, 1));
  BookTraits book = kEpub;
  book.languagePending = true;

  const BookReaderSettings before = readBookReaderSettings(picking(-1), book, onCard);
  EXPECT_EQ(before.profileId, epub);
  EXPECT_TRUE(before.profileAwaitsLanguage);

  book.language = "zh";
  book.languagePending = false;
  EXPECT_NE(book, before.traits) << "what tells that the book is to be resolved again";
  const BookReaderSettings after = readBookReaderSettings(picking(-1), book, onCard);
  EXPECT_EQ(after.profileId, chinese);
  EXPECT_FALSE(after.profileAwaitsLanguage);
  EXPECT_EQ(book, after.traits);
}

TEST_F(BookReaderSettingsTest, ADefaultsMissingCardFontCountsAsUnset) {
  addDefault(FileType::Markdown, cardFont("Literata"));
  const BookReaderSettings settings =
      resolveBookReaderSettings(picking(-1), ReadingProfiles::load(), kMarkdown, notOnCard);
  EXPECT_NE(settings.profileId, 0);
  EXPECT_TRUE(settings.profile.sdFontFamilyOverride.empty());
}

TEST_F(BookReaderSettingsTest, WithNoDefaultForItABookReadsAsWithoutProfiles) {
  addDefault(FileType::Txt, only(Field::LineSpacing, 0));
  BookReaderOverrides own = only(Field::FontSize, CrossPointSettings::DEFAULT_FONT_POINT_SIZE);
  const BookReaderSettings settings = resolveBookReaderSettings(own, ReadingProfiles::load(), kMarkdown, onCard);
  EXPECT_EQ(settings.profileId, 0);
  EXPECT_EQ(settings.profileName, "");
  EXPECT_EQ(settings.profile, BookReaderOverrides{});
  EXPECT_EQ(settings.own, own);
  EXPECT_TRUE(sameLayout(settings, ownOnly(own)));
}

TEST_F(BookReaderSettingsTest, BooksWithoutDefaultsDoNotOpenTheProfiles) {
  ReadingProfiles profiles = ReadingProfiles::load();
  uint8_t id = 0;
  ASSERT_EQ(profiles.add("A", only(Field::LineSpacing, 0), id), ReadingProfiles::Change::Ok);
  ReadingProfiles::forgetDefaults();

  const auto opensFor = [](const int8_t choice, const BookTraits& traits = kMarkdown) {
    const size_t before = HalFile::opens;
    readBookReaderSettings(picking(choice), traits, onCard);
    return HalFile::opens - before;
  };
  EXPECT_EQ(opensFor(0), 0u);
  EXPECT_EQ(opensFor(-1), 1u) << "unknown after a start";
  EXPECT_EQ(opensFor(-1), 0u);
  EXPECT_EQ(opensFor(0), 0u);
  EXPECT_EQ(opensFor(static_cast<int8_t>(id)), 1u);

  ReadingProfile changed = *profiles.find(id);
  changed.defaultFor.fileType = FileType::Markdown;
  ASSERT_EQ(profiles.update(changed), ReadingProfiles::Change::Ok);
  EXPECT_EQ(opensFor(-1), 1u);
  EXPECT_EQ(opensFor(-1, kEpub), 0u) << "no default could apply to an EPUB";
  BookTraits pending = kEpub;
  pending.languagePending = true;
  EXPECT_EQ(opensFor(-1, pending), 0u) << "nor whatever its language turns out to be";
  EXPECT_FALSE(readBookReaderSettings(picking(-1), pending, onCard).profileAwaitsLanguage);
  EXPECT_EQ(readBookReaderSettings(picking(-1), kMarkdown, onCard).profileId, id);
  EXPECT_EQ(readBookReaderSettings(picking(-1), kEpub, onCard).profileId, 0);
  EXPECT_EQ(opensFor(0), 0u);

  ASSERT_EQ(profiles.remove(id), ReadingProfiles::Change::Ok);
  EXPECT_EQ(opensFor(-1), 0u);
  const BookReaderSettings none = readBookReaderSettings(picking(-1), kMarkdown, onCard);
  EXPECT_EQ(none.profileId, 0);
  EXPECT_EQ(none.traits.format, BookFormat::Markdown) << "also without the profiles read";
}

TEST_F(BookReaderSettingsTest, ABookLeftWithoutAProfileKeepsItsOwnValuesAndTraits) {
  addDefault(FileType::Markdown, only(Field::LineSpacing, 0));
  const BookReaderOverrides own = only(Field::FontSize, CrossPointSettings::DEFAULT_FONT_POINT_SIZE);
  const BookReaderSettings left =
      withoutProfile(resolveBookReaderSettings(own, ReadingProfiles::load(), kMarkdown, onCard));
  EXPECT_EQ(left.profileId, 0);
  EXPECT_EQ(left.profileName, "");
  EXPECT_EQ(left.profile, BookReaderOverrides{});
  EXPECT_EQ(left.own, own);
  EXPECT_EQ(left.traits.format, BookFormat::Markdown);
}
