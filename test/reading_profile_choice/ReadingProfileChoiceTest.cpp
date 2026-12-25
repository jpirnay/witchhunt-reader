// What picking a reading profile does to a book's own values, the order "Next profile" goes through, and the options
// of the "Profile" row. Profiles go through the real file, in a folder of each test's own.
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

}  // namespace
