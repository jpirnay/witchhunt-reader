// What picking a reading profile does to a book's own values, the order "Next profile" goes through, the options of
// the "Profile" row, and what saving a book's settings to a profile stores. Profiles go through the real file, in a
// folder of each test's own.
#include <HalStorage.h>
#include <gtest/gtest.h>

#include <filesystem>
#include <string>

#include "BookReaderSettings.h"
#include "CrossPointSettings.h"
#include "ReadingProfileChoice.h"
#include "ReadingProfiles.h"

namespace fs = std::filesystem;

// The real settings type, without the code that loads it.
CrossPointSettings CrossPointSettings::instance;

namespace {

using Field = BookReaderOverrides::Field;

// A value each field can have.
int someValueOf(const Field field) {
  if (field == Field::FontSize) return CrossPointSettings::DEFAULT_FONT_POINT_SIZE;
  if (field == Field::MarginHorizontal) return CrossPointSettings::SCREEN_MARGIN_MIN + 5;
  return 1;
}

void set(BookReaderOverrides& values, const Field field) {
  values.setFromStored(field, someValueOf(field), BookReaderOverrides::current());
}

BookReaderOverrides only(const Field field) {
  BookReaderOverrides values;
  set(values, field);
  return values;
}

// Every value the book can have of its own, a built-in family among them.
BookReaderOverrides everything() {
  BookReaderOverrides values;
  for (uint8_t i = 0; i < BookReaderOverrides::kFieldCount; ++i) {
    const auto field = static_cast<Field>(i);
    if (field != Field::Profile) set(values, field);
  }
  return values;
}

bool isFontField(const Field field) { return field == Field::FontFamily || field == Field::PublisherFonts; }

class ReadingProfileChoiceTest : public ::testing::Test {
 protected:
  void SetUp() override {
    previous_ = fs::current_path();
    const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
    work_ = fs::path(READING_PROFILE_CHOICE_TEST_ROOT) / info->name();
    fs::remove_all(work_);
    fs::create_directories(work_ / "card");
    fs::current_path(work_);
  }
  void TearDown() override {
    fs::current_path(previous_);
    fs::remove_all(work_);
  }

  int8_t add(const char* name, const BookReaderOverrides& values) {
    uint8_t id = 0;
    EXPECT_EQ(profiles.add(name, values, id), ReadingProfiles::Change::Ok);
    return static_cast<int8_t>(id);
  }

  ReadingProfiles profiles = ReadingProfiles::load();

 private:
  fs::path previous_;
  fs::path work_;
};

TEST_F(ReadingProfileChoiceTest, APickDropsWhatTheProfileSetsAndKeepsTheRest) {
  const int8_t sizeOnly = add("Size", only(Field::FontSize));
  BookReaderOverrides own = only(Field::ImageRendering);
  set(own, Field::FontSize);

  const BookReaderOverrides picked = withChoice(own, sizeOnly, profiles);

  BookReaderOverrides expected = only(Field::ImageRendering);
  expected.profileOverride = sizeOnly;
  EXPECT_EQ(picked, expected);
}

TEST_F(ReadingProfileChoiceTest, EveryFieldAProfileSetsIsDropped) {
  for (uint8_t i = 0; i < BookReaderOverrides::kFieldCount; ++i) {
    const auto field = static_cast<Field>(i);
    if (field == Field::Profile || isFontField(field)) continue;
    BookReaderOverrides own = everything();
    dropValuesSetBy(own, only(field));
    BookReaderOverrides expected = everything();
    expected.setFromStored(field, -1, BookReaderOverrides::current());
    EXPECT_EQ(own, expected) << "field " << int{i};
  }
}

TEST_F(ReadingProfileChoiceTest, AProfileThatSetsAnyPartOfTheFontDropsTheWholeFont) {
  BookReaderOverrides cardProfile;
  cardProfile.setSdFontFamilyFromStored("Card");
  BookReaderOverrides builtIn;
  builtIn.fontFamilyOverride = 1;

  BookReaderOverrides builtInBook = only(Field::PublisherFonts);
  builtInBook.fontFamilyOverride = 1;
  BookReaderOverrides cardBook = only(Field::PublisherFonts);
  cardBook.setSdFontFamilyFromStored("Mine");

  for (const BookReaderOverrides& profile : {builtIn, cardProfile, only(Field::PublisherFonts)}) {
    for (const BookReaderOverrides& book : {builtInBook, cardBook}) {
      BookReaderOverrides own = book;
      dropValuesSetBy(own, profile);
      EXPECT_EQ(own, BookReaderOverrides{});
    }
  }
}

TEST_F(ReadingProfileChoiceTest, AProfileWithoutAFontKeepsTheBooks) {
  BookReaderOverrides own = only(Field::PublisherFonts);
  own.setSdFontFamilyFromStored("Mine");
  const BookReaderOverrides before = own;
  dropValuesSetBy(own, only(Field::LineSpacing));
  EXPECT_EQ(own, before);
}

TEST_F(ReadingProfileChoiceTest, AProfilesOwnChoiceOfAProfileDropsNothing) {
  BookReaderOverrides profile;
  profile.profileOverride = 2;
  BookReaderOverrides own = everything();
  own.profileOverride = 4;
  const BookReaderOverrides before = own;
  dropValuesSetBy(own, profile);
  EXPECT_EQ(own, before);
}

TEST_F(ReadingProfileChoiceTest, NoneAndAutomaticDropNothing) {
  add("All", everything());
  for (const int8_t choice : {int8_t{-1}, int8_t{0}}) {
    const BookReaderOverrides picked = withChoice(everything(), choice, profiles);
    BookReaderOverrides expected = everything();
    expected.profileOverride = choice;
    EXPECT_EQ(picked, expected) << int{choice};
  }
}

TEST_F(ReadingProfileChoiceTest, NextGoesNoneThenTheProfilesInOrder) {
  const int8_t a = add("A", only(Field::FontSize));
  const int8_t b = add("B", only(Field::LineSpacing));
  BookReaderSettings book;  // nothing picked, none in effect
  const auto press = [this, &book] {
    const int8_t choice = nextChoice(book, profiles);
    book = resolveBookReaderSettings(withChoice(book.own, choice, profiles), profiles, nullptr);
    return choice;
  };
  EXPECT_EQ(press(), a);
  EXPECT_EQ(press(), b);
  EXPECT_EQ(press(), 0);
  EXPECT_EQ(press(), a);
}

TEST_F(ReadingProfileChoiceTest, NextStartsAtTheProfileInEffectAndNotAtThePick) {
  const int8_t a = add("A", only(Field::FontSize));
  const int8_t b = add("B", only(Field::LineSpacing));
  BookReaderSettings book;
  book.own.profileOverride = -1;
  book.profileId = static_cast<uint8_t>(a);
  EXPECT_EQ(nextChoice(book, profiles), b);
  // A pick whose profile is gone, none in effect: the first one.
  book.own.profileOverride = 99;
  book.profileId = 0;
  EXPECT_EQ(nextChoice(book, profiles), a);
}

TEST_F(ReadingProfileChoiceTest, NextWithoutProfilesIsNone) {
  BookReaderSettings book;
  EXPECT_EQ(nextChoice(book, profiles), 0);
}

TEST_F(ReadingProfileChoiceTest, ThreePressesDropTheUnionOfWhatTheThreeProfilesSet) {
  BookReaderOverrides fontAndSize = only(Field::FontSize);
  fontAndSize.fontFamilyOverride = 1;
  BookReaderOverrides spacing = only(Field::LineSpacing);
  set(spacing, Field::Hyphenation);
  BookReaderOverrides dots = only(Field::GuideDots);
  set(dots, Field::Hyphenation);
  add("A", fontAndSize);
  add("B", spacing);
  add("C", dots);

  BookReaderSettings book;
  book.own = everything();
  for (int press = 0; press < 3; ++press) {
    book = resolveBookReaderSettings(withChoice(book.own, nextChoice(book, profiles), profiles), profiles, nullptr);
  }

  BookReaderOverrides expected = everything();
  for (const Field field : {Field::FontSize, Field::FontFamily, Field::PublisherFonts, Field::LineSpacing,
                            Field::Hyphenation, Field::GuideDots}) {
    expected.setFromStored(field, -1, BookReaderOverrides::current());
  }
  expected.profileOverride = static_cast<int8_t>(book.profileId);
  EXPECT_EQ(book.own, expected);
  EXPECT_EQ(book.profileId, profiles.all()[2].id);
}

TEST_F(ReadingProfileChoiceTest, TheRowOffersAutomaticNoneAndTheProfiles) {
  const int8_t a = add("A", only(Field::FontSize));
  const int8_t b = add("B", only(Field::LineSpacing));
  EXPECT_EQ(profileSlot(-1, profiles), 0);
  EXPECT_EQ(profileSlot(0, profiles), 1);
  EXPECT_EQ(profileSlot(a, profiles), 2);
  EXPECT_EQ(profileSlot(b, profiles), 3);
  EXPECT_EQ(profileChoice(0, profiles), -1);
  EXPECT_EQ(profileChoice(1, profiles), 0);
  EXPECT_EQ(profileChoice(2, profiles), a);
  EXPECT_EQ(profileChoice(3, profiles), b);
}

TEST_F(ReadingProfileChoiceTest, AProfileThatIsGoneShowsAsAutomaticAndASlotPastTheEndIsAutomatic) {
  add("A", only(Field::FontSize));
  EXPECT_EQ(profileSlot(99, profiles), 0);
  EXPECT_EQ(profileChoice(3, profiles), -1);
}

class SaveToProfileTest : public ReadingProfileChoiceTest {
 protected:
  void SetUp() override {
    ReadingProfileChoiceTest::SetUp();
    publisherFonts_ = SETTINGS.publisherFonts;
  }
  void TearDown() override {
    HalStorage::failReadOpens = false;
    SETTINGS.publisherFonts = publisherFonts_;
    ReadingProfileChoiceTest::TearDown();
  }

  BookReaderSettings resolve(const BookReaderOverrides& own) {
    return resolveBookReaderSettings(own, profiles, nullptr);
  }

  // What a save of `book` stores when `writer` is the object that writes it.
  static BookReaderOverrides savedBack(const BookReaderSettings& book, const ReadingProfiles& writer) {
    return valuesToSave(resolveBookReaderSettings(book.own, writer, /*familyOnCard=*/nullptr));
  }

  // Changes `id` to what saving `book` to it stores, and returns what the file then holds.
  BookReaderOverrides saveTo(const int8_t id, const BookReaderSettings& book) {
    ReadingProfiles writer = ReadingProfiles::load();
    const ReadingProfile* old = writer.find(static_cast<uint8_t>(id));
    if (old == nullptr) {
      ADD_FAILURE() << "no profile " << int{id};
      return {};
    }
    ReadingProfile changed = *old;
    changed.values = savedBack(book, writer);
    EXPECT_EQ(writer.update(changed), ReadingProfiles::Change::Ok);
    const ReadingProfiles read = ReadingProfiles::load();
    const ReadingProfile* stored = read.find(static_cast<uint8_t>(id));
    return stored != nullptr ? stored->values : BookReaderOverrides{};
  }

  // The book as it is after saving: nothing of its own but the profile the values went into.
  BookReaderSettings savedAsProfile(const BookReaderSettings& book) {
    BookReaderOverrides own;
    own.profileOverride = add("Saved", valuesToSave(book));
    return resolve(own);
  }

 private:
  uint8_t publisherFonts_ = 0;
};

TEST_F(SaveToProfileTest, AValueOnlyTheGlobalSettingHasIsNotSaved) {
  SETTINGS.publisherFonts = CrossPointSettings::PUBLISHER_FONTS_ALL;
  EXPECT_EQ(valuesToSave(BookReaderSettings{}), BookReaderOverrides{});
}

TEST_F(SaveToProfileTest, TheBooksOwnValueComesBeforeItsProfiles) {
  BookReaderSettings book;
  book.profile.paragraphAlignmentOverride = 1;
  book.profile.hyphenationOverride = 1;
  book.own.paragraphAlignmentOverride = 2;
  book.own.guideDotsOverride = 1;

  BookReaderOverrides expected;
  expected.paragraphAlignmentOverride = 2;
  expected.hyphenationOverride = 1;
  expected.guideDotsOverride = 1;
  EXPECT_EQ(valuesToSave(book), expected);
}

TEST_F(SaveToProfileTest, TheBooksOwnOffComesBeforeItsProfilesOn) {
  BookReaderSettings book;
  book.profile.hyphenationOverride = 1;
  book.own.hyphenationOverride = 0;
  EXPECT_EQ(valuesToSave(book).hyphenationOverride, 0);
}

TEST_F(SaveToProfileTest, SavingBackKeepsTheNameOfAFontThatIsNotOnTheCard) {
  BookReaderOverrides values = only(Field::LineSpacing);
  values.setSdFontFamilyFromStored("Gone");
  const int8_t id = add("Mine", values);
  BookReaderOverrides own = only(Field::Hyphenation);
  own.profileOverride = id;
  const BookReaderSettings book = resolveBookReaderSettings(own, profiles, [](const char*) { return false; });

  const BookReaderOverrides stored = saveTo(id, book);

  EXPECT_EQ(stored.sdFontFamilyOverride, "Gone");
  EXPECT_EQ(stored.lineSpacingOverride, values.lineSpacingOverride);
  EXPECT_EQ(stored.hyphenationOverride, own.hyphenationOverride);
}

TEST_F(SaveToProfileTest, SavingAfterAnUnreadableLoadKeepsTheProfilesOtherValues) {
  const int8_t id = add("Mine", only(Field::LineSpacing));
  BookReaderOverrides own = only(Field::Hyphenation);
  own.profileOverride = id;
  HalStorage::failReadOpens = true;
  const BookReaderSettings book = resolveBookReaderSettings(own, ReadingProfiles::load(), nullptr);
  HalStorage::failReadOpens = false;
  ASSERT_EQ(book.profileId, 0);

  const BookReaderOverrides stored = saveTo(id, book);

  EXPECT_EQ(stored.lineSpacingOverride, only(Field::LineSpacing).lineSpacingOverride);
  EXPECT_EQ(stored.hyphenationOverride, own.hyphenationOverride);
}

TEST_F(SaveToProfileTest, TheChoiceOfAProfileIsNotSaved) {
  const int8_t id = add("Old", only(Field::LineSpacing));
  BookReaderOverrides own;
  own.profileOverride = id;
  EXPECT_EQ(valuesToSave(resolve(own)).profileOverride, -1);
}

TEST_F(SaveToProfileTest, TheBooksOwnFontIsSavedAloneWithPublisherFontsOff) {
  SETTINGS.publisherFonts = CrossPointSettings::PUBLISHER_FONTS_ALL;
  BookReaderSettings builtIn;
  builtIn.profile.setSdFontFamilyFromStored("Theirs");
  builtIn.own.fontFamilyOverride = 1;
  BookReaderOverrides expected;
  expected.fontFamilyOverride = 1;
  expected.publisherFontsOverride = CrossPointSettings::PUBLISHER_FONTS_OFF;
  EXPECT_EQ(valuesToSave(builtIn), expected);

  BookReaderSettings card;
  card.profile.fontFamilyOverride = 1;
  card.profile.publisherFontsOverride = CrossPointSettings::PUBLISHER_FONTS_BODY;
  card.own.setSdFontFamilyFromStored("Mine");
  card.own.publisherFontsOverride = CrossPointSettings::PUBLISHER_FONTS_ALL;
  BookReaderOverrides expectedCard;
  expectedCard.setSdFontFamilyFromStored("Mine");
  expectedCard.publisherFontsOverride = CrossPointSettings::PUBLISHER_FONTS_OFF;
  EXPECT_EQ(valuesToSave(card), expectedCard);
}

TEST_F(SaveToProfileTest, AProfilesFontAndTheBooksPublisherFontsAreBothKept) {
  BookReaderSettings book;
  book.profile.setSdFontFamilyFromStored("Theirs");
  book.own.publisherFontsOverride = CrossPointSettings::PUBLISHER_FONTS_ALL;
  BookReaderOverrides expected;
  expected.setSdFontFamilyFromStored("Theirs");
  expected.publisherFontsOverride = CrossPointSettings::PUBLISHER_FONTS_ALL;
  EXPECT_EQ(valuesToSave(book), expected);

  BookReaderSettings builtIn;
  builtIn.profile.fontFamilyOverride = 1;
  builtIn.own.publisherFontsOverride = CrossPointSettings::PUBLISHER_FONTS_ALL;
  BookReaderOverrides expectedBuiltIn;
  expectedBuiltIn.fontFamilyOverride = 1;
  expectedBuiltIn.publisherFontsOverride = CrossPointSettings::PUBLISHER_FONTS_ALL;
  EXPECT_EQ(valuesToSave(builtIn), expectedBuiltIn);
}

TEST_F(SaveToProfileTest, ABookWithoutAFontOfItsOwnIsLaidOutTheSameAfterSaving) {
  SETTINGS.publisherFonts = CrossPointSettings::PUBLISHER_FONTS_ALL;
  BookReaderOverrides values = everything();
  values.fontFamilyOverride = -1;
  values.publisherFontsOverride = -1;
  BookReaderOverrides cardFont = only(Field::LineSpacing);
  cardFont.setSdFontFamilyFromStored("Card");
  const int8_t withCard = add("Card", cardFont);
  const int8_t withBuiltIn = add("Built in", only(Field::FontFamily));

  for (const int8_t choice : {int8_t{-1}, withCard, withBuiltIn}) {
    for (BookReaderOverrides own : {BookReaderOverrides{}, values, only(Field::PublisherFonts)}) {
      own.profileOverride = choice;
      const BookReaderSettings before = resolve(own);
      const BookReaderSettings after = savedAsProfile(before);
      EXPECT_TRUE(sameLayout(before, after)) << int{choice};
      ASSERT_EQ(profiles.remove(after.profileId), ReadingProfiles::Change::Ok);
    }
  }
}

// sameLayout() is false here by design: the font is no longer the book's own, so Publisher Fonts and the language's
// stand-in font may apply to it again. What is drawn stays.
TEST_F(SaveToProfileTest, ABookWithAFontOfItsOwnLooksTheSameAfterSaving) {
  SETTINGS.publisherFonts = CrossPointSettings::PUBLISHER_FONTS_ALL;
  BookReaderOverrides builtIn = everything();
  builtIn.publisherFontsOverride = CrossPointSettings::PUBLISHER_FONTS_ALL;
  BookReaderOverrides card = builtIn;
  card.setSdFontFamilyFromStored("Mine");
  card.fontFamilyOverride = -1;

  for (const BookReaderOverrides& own : {builtIn, card}) {
    const BookReaderSettings before = resolve(own);
    const BookReaderSettings after = savedAsProfile(before);

    for (uint8_t i = 0; i < BookReaderOverrides::kFieldCount; ++i) {
      const auto field = static_cast<Field>(i);
      if (isFontField(field)) continue;
      EXPECT_EQ(after.value(field), before.value(field)) << "field " << int{i};
    }
    EXPECT_FALSE(after.hasOwnFont());
    EXPECT_STREQ(after.baseSdFontFamily(), before.own.sdFontFamilyOverride.c_str());
    if (before.own.fontFamilyOverride >= 0) {
      EXPECT_EQ(after.baseFontFamily(), before.own.fontFamilyOverride);
    }
    EXPECT_EQ(CrossPointSettings::publisherFontsFor(after.own.publisherFontsOverride,
                                                    static_cast<uint8_t>(after.base(Field::PublisherFonts))),
              CrossPointSettings::PUBLISHER_FONTS_OFF);
    ASSERT_EQ(profiles.remove(after.profileId), ReadingProfiles::Change::Ok);
  }
}

TEST_F(SaveToProfileTest, AProfileNameIsTrimmedAtBothEndsAndSpacesAloneAreEmpty) {
  EXPECT_EQ(trimmedProfileName("  Old books  "), "Old books");
  EXPECT_EQ(trimmedProfileName("Plain"), "Plain");
  EXPECT_EQ(trimmedProfileName("   "), "");
  EXPECT_EQ(trimmedProfileName(""), "");
}

}  // namespace
