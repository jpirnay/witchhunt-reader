// What picking a reading profile does to a book's own values, the order "Next profile" goes through, the options of
// the "Profile" row, what saving a book's settings to a profile stores, and where a change on the reader bars' Layout
// tab goes. Profiles go through the real file, in a folder of each test's own.
#include <HalStorage.h>
#include <gtest/gtest.h>

#include <cstdio>
#include <filesystem>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>

#include "BookReaderSettings.h"
#include "CrossPointSettings.h"
#include "ReadingProfileChoice.h"
#include "ReadingProfiles.h"
#include "activities/reader/ReaderLayoutControls.h"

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
    ReadingProfiles::forgetDefaults();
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
  cardProfile.setSdFontFamilyFromStored("Pressed");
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
    book = resolveBookReaderSettings(withChoice(book.own, choice, profiles), profiles, {}, nullptr);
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
    book = resolveBookReaderSettings(withChoice(book.own, nextChoice(book, profiles), profiles), profiles, {}, nullptr);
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
    return resolveBookReaderSettings(own, profiles, {}, nullptr);
  }

  // What a save of `book` stores when `writer` is the object that writes it.
  static BookReaderOverrides savedBack(const BookReaderSettings& book, const ReadingProfiles& writer) {
    return valuesToSave(resolveBookReaderSettings(book.own, writer, {}, /*familyOnCard=*/nullptr));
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
  const BookReaderSettings book = resolveBookReaderSettings(own, profiles, {}, [](const char*) { return false; });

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
  const BookReaderSettings book = resolveBookReaderSettings(own, ReadingProfiles::load(), {}, nullptr);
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
  cardFont.setSdFontFamilyFromStored("Pressed");
  const int8_t withCard = add("Pressed", cardFont);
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

// The book's file, in the test's own folder.
bool storeOnCard(const std::string& path, BookReaderOverrides& own) { return BookReaderOverridesFile::save(path, own); }

TEST_F(SaveToProfileTest, TheBookHasTheProfileOnTheCardAsSoonAsItIsSaved) {
  BookReaderOverrides own = everything();
  ASSERT_TRUE(storeOnCard("card", own));
  const int8_t id = add("Mine", valuesToSave(resolve(own)));

  EXPECT_TRUE(takeSavedProfile(own, static_cast<uint8_t>(id), "card", storeOnCard));

  BookReaderOverrides expected;
  expected.profileOverride = id;
  EXPECT_EQ(own, expected);
  BookReaderOverrides stored;
  ASSERT_EQ(BookReaderOverridesFile::load("card", stored), BookReaderOverridesFile::Loaded::Yes);
  EXPECT_EQ(stored, expected);
}

TEST_F(SaveToProfileTest, ABookThatCannotBeStoredKeepsItsOwnValues) {
  const BookReaderOverrides before = everything();
  BookReaderOverrides own = before;
  ASSERT_TRUE(storeOnCard("card", own));
  const int8_t id = add("Mine", valuesToSave(resolve(before)));

  HalFile::failWritesFrom = 0;
  const bool taken = takeSavedProfile(own, static_cast<uint8_t>(id), "card", storeOnCard);
  HalFile::failWritesFrom = -1;

  EXPECT_FALSE(taken);
  EXPECT_EQ(own, before);
  BookReaderOverrides stored;
  ASSERT_EQ(BookReaderOverridesFile::load("card", stored), BookReaderOverridesFile::Loaded::Yes);
  EXPECT_EQ(stored, before);
}

TEST_F(SaveToProfileTest, AProfileNameIsTrimmedAtBothEndsAndSpacesAloneAreEmpty) {
  EXPECT_EQ(trimmedProfileName("  Old books  "), "Old books");
  EXPECT_EQ(trimmedProfileName("Plain"), "Plain");
  EXPECT_EQ(trimmedProfileName("   "), "");
  EXPECT_EQ(trimmedProfileName(""), "");
}

// The fields the Layout sheet shows, its font's two among them.
constexpr Field kTabFields[] = {Field::FontSize,
                                Field::LineSpacing,
                                Field::MarginHorizontal,
                                Field::TextDarkness,
                                Field::Hyphenation,
                                Field::EmbeddedStyle,
                                Field::ExtraParagraphSpacing,
                                Field::ParagraphAlignment,
                                Field::FontFamily,
                                Field::PublisherFonts,
                                Field::FontWeight,
                                Field::WordSpacing,
                                Field::CharacterSpacing};

using ReaderLayout::Control;

constexpr uint16_t bits(const Control control) { return ReaderLayoutChange::bitOf(control); }
constexpr uint16_t kFont = ReaderLayoutChange::kFontBit;

// A book with the Layout sheet open, and what the reader does with storesFor()'s answer: the profile to the file, the
// settings to SETTINGS, and the book's settings resolved again.
class LayoutStoresTest : public ReadingProfileChoiceTest {
 protected:
  void SetUp() override {
    ReadingProfileChoiceTest::SetUp();
    SETTINGS.fontPointSize = 14;
    SETTINGS.lineSpacing = CrossPointSettings::LINE_SPACING_100;
    SETTINGS.publisherFonts = CrossPointSettings::PUBLISHER_FONTS_OFF;
    SETTINGS.fontFamily = CrossPointSettings::SERIF;
    SETTINGS.sdFontFamilyName[0] = '\0';
  }
  void TearDown() override {
    SETTINGS.fontPointSize = CrossPointSettings::DEFAULT_FONT_POINT_SIZE;
    SETTINGS.publisherFonts = CrossPointSettings::PUBLISHER_FONTS_OFF;
    SETTINGS.sdFontFamilyName[0] = '\0';
    ReadingProfileChoiceTest::TearDown();
  }

  static void setGlobalCardFont(const char* name) {
    snprintf(SETTINGS.sdFontFamilyName, sizeof(SETTINGS.sdFontFamilyName), "%s", name);
  }

  // The book is read with `own` values and the profile `id` (0: none).
  void open(BookReaderOverrides own, const int8_t id = 0) {
    if (id != 0) own.profileOverride = id;
    book = resolveBookReaderSettings(own, profiles, {}, familyOnCard);
    offer(own.profileOverride);
  }

  void offer(const int8_t choice) {
    BookReaderOverrides pick;
    pick.profileOverride = choice;
    offered.settings = resolveBookReaderSettings(pick, profiles, {}, familyOnCard);
    offered.settings.own = {};
    offered.choice = choice;
  }

  // The fonts as the tab counts them (ReaderLayoutValues::font): the book's own, the built-in families, the card's.
  static LayoutFont fontOf(const uint8_t option) {
    if (option == 0) return {};
    if (option <= std::size(kBuiltins)) return {kBuiltins[option - 1], ""};
    return {-1, kCards[option - 1 - std::size(kBuiltins)]};
  }
  static uint8_t optionOf(const int8_t family, const std::string_view card) {
    for (uint8_t option = 1; option < kFonts; ++option) {
      const LayoutFont font = fontOf(option);
      if (card.empty() ? font.card.empty() && font.family == family : font.card == card) return option;
    }
    ADD_FAILURE() << "no such font: " << int{family} << " " << card;
    return 0;
  }
  static constexpr int8_t kBuiltins[] = {CrossPointSettings::SERIF, CrossPointSettings::NOTOSANS};
  static constexpr const char* kCards[] = {"Global", "Mine", "Pressed", "Theirs"};
  static constexpr uint8_t kFonts = 1 + std::size(kBuiltins) + std::size(kCards);

  // The tab's values of a book read with `settings`, as the reader makes them.
  static ReaderLayoutValues shownOf(const BookReaderSettings& settings) {
    ReaderLayoutValues values;
    if (settings.hasOwnFont()) {
      values.font = optionOf(settings.own.fontFamilyOverride, settings.own.sdFontFamilyOverride);
    } else if (settings.publisherFonts() == CrossPointSettings::PUBLISHER_FONTS_OFF) {
      values.font = optionOf(static_cast<int8_t>(settings.baseFontFamily()), settings.baseSdFontFamily());
    }
    values.fontSize = static_cast<uint8_t>(settings.value(Field::FontSize));
    values.lineSpacing = static_cast<uint8_t>(settings.value(Field::LineSpacing));
    values.marginHorizontal = static_cast<uint8_t>(settings.value(Field::MarginHorizontal));
    values.extraParagraphSpacing = settings.value(Field::ExtraParagraphSpacing) != 0;
    values.paragraphAlignment = static_cast<uint8_t>(settings.value(Field::ParagraphAlignment));
    values.hyphenation = settings.value(Field::Hyphenation) != 0;
    values.textDarkness = static_cast<uint8_t>(settings.value(Field::TextDarkness));
    values.fontWeight = static_cast<uint8_t>(settings.value(Field::FontWeight));
    values.wordSpacing = static_cast<uint8_t>(settings.value(Field::WordSpacing));
    values.letterSpacing = static_cast<uint8_t>(settings.value(Field::CharacterSpacing));
    values.embeddedStyle = settings.value(Field::EmbeddedStyle) != 0;
    return values;
  }
  ReaderLayoutValues shown() const { return shownOf(book); }

  ReaderLayoutChange change(const LayoutScope scope, const uint16_t pressed = 0) const {
    ReaderLayoutChange made;
    made.values = shown();
    made.scope = scope;
    made.pressed = pressed;
    return made;
  }

  // `fontAtEntry`: the tab's, null where only one change is made.
  LayoutStores apply(const ReaderLayoutChange& made, const LayoutFont& font = {},
                     std::optional<ScopeFont>* const fontAtEntry = nullptr) {
    // The reader reads the card only for a change that has something to store there.
    const ReadingProfile* const stored =
        made.scope == LayoutScope::Profile && made.toStore() != 0 ? profiles.find(offered.settings.profileId) : nullptr;
    const LayoutStores stores = storesFor(made, font, book, offered, stored, languageFontStandsIn, fontAtEntry);
    if (stores.writeProfile) {
      ReadingProfile changed = *stored;
      changed.values = stores.profile;
      EXPECT_EQ(profiles.update(changed), ReadingProfiles::Change::Ok);
      offer(offered.choice);
    }
    if (stores.writeGlobals) setGlobalReaderValues(stores.globals);
    book = resolveBookReaderSettings(stores.own, profiles, {}, familyOnCard);
    return stores;
  }

  const BookReaderOverrides& storedProfile() const { return profiles.find(offered.settings.profileId)->values; }

  // The card font the book is drawn in, "" for a built-in family.
  std::string cardFontDrawn() const {
    return book.own.sdFontFamilyOverride.empty() ? book.baseSdFontFamily() : book.own.sdFontFamilyOverride;
  }

  LaidOutWith laidOut() const { return {book, shown(), book.publisherFonts(), languageFontStandsIn}; }
  // What the change since `before` makes of the chapter.
  Relayout relayout(const LaidOutWith& before) const { return relayoutAfter(before, book, shown()); }

  BookReaderSettings book;
  OfferedProfile offered;
  bool languageFontStandsIn = false;
  bool (*familyOnCard)(const char*) = nullptr;
};

BookReaderOverrides cardFont(const char* name) {
  BookReaderOverrides values;
  values.setSdFontFamilyFromStored(name);
  return values;
}

TEST_F(LayoutStoresTest, TheTabOpensOnTheBooksValuesElseOnItsProfilesElseOnAllBooks) {
  const int8_t id = add("P", only(Field::LineSpacing));
  open({});
  EXPECT_EQ(firstScope(book), LayoutScope::AllBooks);
  open({}, id);
  EXPECT_EQ(firstScope(book), LayoutScope::Profile);
  for (const Field field : kTabFields) {
    open(only(field), id);
    EXPECT_EQ(firstScope(book), LayoutScope::ThisBook) << "field " << static_cast<int>(field);
  }
  open(cardFont("Mine"));
  EXPECT_EQ(firstScope(book), LayoutScope::ThisBook);
  // A value of its own that the tab does not show.
  open(only(Field::GuideDots));
  EXPECT_EQ(firstScope(book), LayoutScope::AllBooks);
}

TEST_F(LayoutStoresTest, ThisBookTakesEveryValueOnShowAndKeepsItsProfile) {
  const int8_t id = add("P", only(Field::LineSpacing));
  open({}, id);
  ReaderLayoutChange made = change(LayoutScope::ThisBook, bits(Control::Size));
  made.values.fontSize = 18;
  const LayoutStores stores = apply(made);
  for (const Field field : kTabFields) {
    EXPECT_GE(stores.own.get(field), 0) << "field " << static_cast<int>(field);
  }
  EXPECT_EQ(stores.own.fontSizeOverride, 18);
  EXPECT_EQ(stores.own.lineSpacingOverride, only(Field::LineSpacing).lineSpacingOverride);
  EXPECT_EQ(stores.own.profileOverride, id);
  EXPECT_FALSE(stores.writeProfile);
  EXPECT_FALSE(stores.writeGlobals);
}

TEST_F(LayoutStoresTest, ThisBookKeepsPublisherFontsAsTheyAre) {
  for (const auto mode : {CrossPointSettings::PUBLISHER_FONTS_BODY, CrossPointSettings::PUBLISHER_FONTS_ACCENTS,
                          CrossPointSettings::PUBLISHER_FONTS_ALL}) {
    SETTINGS.publisherFonts = mode;
    open({});
    const LayoutStores stores = apply(change(LayoutScope::ThisBook, bits(Control::Size)));
    EXPECT_EQ(stores.own.publisherFontsOverride, mode);
    EXPECT_FALSE(book.hasOwnFont());
  }
}

TEST_F(LayoutStoresTest, ThisBookTakesTheFamilyItIsDrawnInWherePublisherFontsAreOff) {
  open({});
  EXPECT_EQ(apply(change(LayoutScope::ThisBook), {CrossPointSettings::NOTOSANS, ""}).own.fontFamilyOverride,
            CrossPointSettings::SERIF);
  setGlobalCardFont("Global");
  open({});
  EXPECT_EQ(apply(change(LayoutScope::ThisBook)).own.sdFontFamilyOverride, "Global");
  open({}, add("P", cardFont("Theirs")));
  const LayoutStores stores = apply(change(LayoutScope::ThisBook));
  EXPECT_EQ(stores.own.sdFontFamilyOverride, "Theirs");
  EXPECT_EQ(stores.own.publisherFontsOverride, CrossPointSettings::PUBLISHER_FONTS_OFF);
}

TEST_F(LayoutStoresTest, ThisBookKeepsAFontOfItsOwn) {
  open(cardFont("Mine"));
  EXPECT_EQ(apply(change(LayoutScope::ThisBook, bits(Control::Line))).own.sdFontFamilyOverride, "Mine");
}

TEST_F(LayoutStoresTest, ALanguagesFontGoesOnStandingInUntilTheFontIsPressed) {
  languageFontStandsIn = true;
  open({});
  BookReaderOverrides own = apply(change(LayoutScope::ThisBook, bits(Control::Size))).own;
  EXPECT_FALSE(book.hasOwnFont());
  EXPECT_EQ(own.publisherFontsOverride, -1);
  EXPECT_EQ(own.fontSizeOverride, 14);

  own = apply(change(LayoutScope::ThisBook, bits(Control::Size) | kFont), {-1, "Pressed"}).own;
  EXPECT_EQ(own.sdFontFamilyOverride, "Pressed");
}

TEST_F(LayoutStoresTest, AFontPressedForThisBookIsItsOwn) {
  SETTINGS.publisherFonts = CrossPointSettings::PUBLISHER_FONTS_BODY;
  open({});
  EXPECT_EQ(apply(change(LayoutScope::ThisBook, kFont), {CrossPointSettings::NOTOSANS, ""}).own.fontFamilyOverride,
            CrossPointSettings::NOTOSANS);
  // Round to the book's own fonts, which one press cannot say more about than that they are wanted.
  const LayoutStores stores = apply(change(LayoutScope::ThisBook, kFont));
  EXPECT_FALSE(book.hasOwnFont());
  EXPECT_EQ(stores.own.publisherFontsOverride, CrossPointSettings::PUBLISHER_FONTS_ALL);
}

TEST_F(LayoutStoresTest, AllBooksChangesOnlyThePressedSettings) {
  SETTINGS.publisherFonts = CrossPointSettings::PUBLISHER_FONTS_BODY;
  open({});
  ReaderLayoutChange made = change(LayoutScope::AllBooks, bits(Control::Size));
  made.values.fontSize = 18;
  const LayoutStores stores = apply(made);
  EXPECT_TRUE(stores.writeGlobals);
  BookReaderOverrides expected;
  expected.fontSizeOverride = 18;
  EXPECT_EQ(stores.globals, expected);
  EXPECT_EQ(SETTINGS.fontPointSize, 18);
  EXPECT_EQ(SETTINGS.publisherFonts, CrossPointSettings::PUBLISHER_FONTS_BODY);
}

TEST_F(LayoutStoresTest, EachControlChangesItsOwnSetting) {
  open({});
  ReaderLayoutValues values;
  values.fontSize = 18;
  values.lineSpacing = 6;
  values.marginHorizontal = 25;
  values.textDarkness = CrossPointSettings::DARKNESS_MAXIMUM;
  values.fontWeight = CrossPointSettings::FONT_WEIGHT_ONE;
  values.wordSpacing = 7;
  values.letterSpacing = 3;
  values.extraParagraphSpacing = true;
  values.paragraphAlignment = CrossPointSettings::RIGHT_ALIGN;
  values.hyphenation = true;
  values.embeddedStyle = false;
  const struct {
    Control control;
    Field field;
    int value;
  } expected[] = {
      {Control::Size, Field::FontSize, 18},
      {Control::Line, Field::LineSpacing, 6},
      {Control::Margin, Field::MarginHorizontal, 25},
      {Control::Darkness, Field::TextDarkness, CrossPointSettings::DARKNESS_MAXIMUM},
      {Control::Weight, Field::FontWeight, CrossPointSettings::FONT_WEIGHT_ONE},
      {Control::Word, Field::WordSpacing, 7},
      {Control::Letter, Field::CharacterSpacing, 3},
      {Control::Paragraph, Field::ExtraParagraphSpacing, 1},
      {Control::Align, Field::ParagraphAlignment, CrossPointSettings::RIGHT_ALIGN},
      {Control::Hyphenation, Field::Hyphenation, 1},
      {Control::BookStyle, Field::EmbeddedStyle, 0},
  };
  static_assert(std::size(expected) == ReaderLayout::kControlCount);
  for (const auto& e : expected) {
    ReaderLayoutChange made = change(LayoutScope::AllBooks, bits(e.control));
    made.values = values;
    BookReaderOverrides only;
    only.setFromStored(e.field, e.value, BookReaderOverrides::current());
    EXPECT_EQ(storesFor(made, {}, book, {}, nullptr, false, nullptr).globals, only) << static_cast<int>(e.control);
  }
}

TEST_F(LayoutStoresTest, AllBooksClearsTheBooksValuesAndTakesItOutOfItsProfile) {
  const int8_t id = add("P", only(Field::LineSpacing));
  open(everything(), id);
  const LayoutStores stores = apply(change(LayoutScope::AllBooks, bits(Control::Size)));
  BookReaderOverrides expected = everything();
  for (const Field field : kTabFields) expected.setFromStored(field, -1, BookReaderOverrides::current());
  expected.profileOverride = 0;
  EXPECT_EQ(stores.own, expected);
  EXPECT_EQ(book.profileId, 0);
  EXPECT_FALSE(stores.writeProfile);
}

// A book in its file type's default has picked nothing, and going round the sheet's scopes puts that back.
TEST_F(LayoutStoresTest, ABookInItsDefaultLeavesItForAllBooksAndGoesBackToAutomatic) {
  const int8_t id = add("P", only(Field::LineSpacing));
  ReadingProfile changed = *profiles.find(static_cast<uint8_t>(id));
  changed.defaultFor.fileType = ReadingProfile::DefaultFor::FileType::Epub;
  ASSERT_EQ(profiles.update(changed), ReadingProfiles::Change::Ok);
  open({});
  ASSERT_EQ(book.profileId, id);
  EXPECT_EQ(firstScope(book), LayoutScope::Profile);

  EXPECT_EQ(apply(change(LayoutScope::ThisBook)).own.profileOverride, -1);
  EXPECT_EQ(apply(change(LayoutScope::AllBooks)).own.profileOverride, 0);
  EXPECT_EQ(book.profileId, 0);
  EXPECT_EQ(apply(change(LayoutScope::Profile)).own, BookReaderOverrides{});
  EXPECT_EQ(book.profileId, id);
}

TEST_F(LayoutStoresTest, AllBooksLeavesTheChoiceOfABookWithoutAProfile) {
  open({});
  EXPECT_EQ(apply(change(LayoutScope::AllBooks, bits(Control::Size))).own.profileOverride, -1);
}

TEST_F(LayoutStoresTest, AllBooksWithNothingPressedChangesNoSetting) {
  SETTINGS.publisherFonts = CrossPointSettings::PUBLISHER_FONTS_BODY;
  open(everything());
  EXPECT_FALSE(apply(change(LayoutScope::AllBooks)).writeGlobals);
  EXPECT_EQ(SETTINGS.publisherFonts, CrossPointSettings::PUBLISHER_FONTS_BODY);
}

TEST_F(LayoutStoresTest, AFontPressedForAllBooksBringsPublisherFontsOff) {
  SETTINGS.publisherFonts = CrossPointSettings::PUBLISHER_FONTS_BODY;
  open({});
  apply(change(LayoutScope::AllBooks, kFont), {-1, "Pressed"});
  EXPECT_STREQ(SETTINGS.sdFontFamilyName, "Pressed");
  EXPECT_EQ(SETTINGS.publisherFonts, CrossPointSettings::PUBLISHER_FONTS_OFF);
  apply(change(LayoutScope::AllBooks, kFont), {CrossPointSettings::NOTOSANS, ""});
  EXPECT_STREQ(SETTINGS.sdFontFamilyName, "");
  EXPECT_EQ(SETTINGS.fontFamily, CrossPointSettings::NOTOSANS);
  // The book's own fonts: the family stays, for the books that have none.
  apply(change(LayoutScope::AllBooks, kFont));
  EXPECT_EQ(SETTINGS.publisherFonts, CrossPointSettings::PUBLISHER_FONTS_ALL);
  EXPECT_EQ(SETTINGS.fontFamily, CrossPointSettings::NOTOSANS);
}

TEST_F(LayoutStoresTest, AProfileTakesOnlyThePressedValues) {
  const int8_t id = add("P", only(Field::LineSpacing));
  open(everything(), id);
  ReaderLayoutChange made = change(LayoutScope::Profile, bits(Control::Size));
  made.values.fontSize = 18;
  const LayoutStores stores = apply(made);
  EXPECT_TRUE(stores.writeProfile);
  EXPECT_FALSE(stores.writeGlobals);
  BookReaderOverrides expected = only(Field::LineSpacing);
  expected.fontSizeOverride = 18;
  EXPECT_EQ(storedProfile(), expected);
  for (const Field field : kTabFields) EXPECT_EQ(stores.own.get(field), -1) << static_cast<int>(field);
  EXPECT_EQ(stores.own.guideDotsOverride, 1);
  EXPECT_EQ(book.value(Field::FontSize), 18);
}

TEST_F(LayoutStoresTest, AProfileWithNothingPressedIsNotWritten) {
  open(only(Field::FontSize), add("P", only(Field::LineSpacing)));
  EXPECT_FALSE(apply(change(LayoutScope::Profile)).writeProfile);
  // The same values again, after they were stored.
  ReaderLayoutChange made = change(LayoutScope::Profile, bits(Control::Size));
  made.values.fontSize = 18;
  EXPECT_TRUE(apply(made).writeProfile);
  EXPECT_FALSE(apply(made).writeProfile);
}

TEST_F(LayoutStoresTest, TheProfileComesBackAsItWasChosen) {
  const int8_t id = add("P", only(Field::LineSpacing));
  for (const int8_t choice : {id, int8_t{-1}}) {  // picked for the book, or a default
    BookReaderSettings leftIt;
    leftIt.own.profileOverride = 0;
    for (const LayoutScope scope : {LayoutScope::Profile, LayoutScope::ThisBook}) {
      EXPECT_EQ(storesFor(change(scope), {}, leftIt, {{}, choice}, nullptr, false, nullptr).own.profileOverride,
                choice);
    }
  }
}

TEST_F(LayoutStoresTest, AFontPressedForAProfileBringsPublisherFontsOff) {
  SETTINGS.publisherFonts = CrossPointSettings::PUBLISHER_FONTS_ALL;
  open({}, add("P", only(Field::LineSpacing)));
  apply(change(LayoutScope::Profile, kFont), {-1, "Pressed"});
  EXPECT_EQ(storedProfile().sdFontFamilyOverride, "Pressed");
  EXPECT_EQ(storedProfile().publisherFontsOverride, CrossPointSettings::PUBLISHER_FONTS_OFF);
  apply(change(LayoutScope::Profile, kFont), {CrossPointSettings::NOTOSANS, ""});
  EXPECT_EQ(storedProfile().sdFontFamilyOverride, "");
  EXPECT_EQ(storedProfile().fontFamilyOverride, CrossPointSettings::NOTOSANS);
  apply(change(LayoutScope::Profile, kFont));
  EXPECT_EQ(storedProfile().publisherFontsOverride, CrossPointSettings::PUBLISHER_FONTS_ALL);
  EXPECT_EQ(storedProfile().fontFamilyOverride, CrossPointSettings::NOTOSANS);
}

TEST_F(LayoutStoresTest, AProfileKeepsTheNameOfAFontThatIsNotOnTheCard) {
  familyOnCard = [](const char*) { return false; };
  open({}, add("P", cardFont("Gone")));
  ASSERT_EQ(book.profile.sdFontFamilyOverride, "");
  ReaderLayoutChange made = change(LayoutScope::Profile, bits(Control::Size));
  made.values.fontSize = 18;
  apply(made);
  EXPECT_EQ(storedProfile().sdFontFamilyOverride, "Gone");
  EXPECT_EQ(storedProfile().fontSizeOverride, 18);
}

// A profile of the book's that was deleted: the book is read without one, and its choice is not the tab's to change.
TEST_F(LayoutStoresTest, AProfileThatIsGoneStaysChosen) {
  BookReaderOverrides own;
  own.profileOverride = 77;
  for (const LayoutScope scope : {LayoutScope::ThisBook, LayoutScope::AllBooks, LayoutScope::Profile}) {
    open(own);
    ASSERT_EQ(book.profileId, 0);
    const LayoutStores stores = apply(change(scope, bits(Control::Size)));
    EXPECT_EQ(stores.own.profileOverride, 77) << static_cast<int>(scope);
    EXPECT_EQ(stores.own.fontSizeOverride >= 0, scope == LayoutScope::ThisBook);
    EXPECT_EQ(stores.writeGlobals, scope == LayoutScope::AllBooks);
    EXPECT_FALSE(stores.writeProfile);
  }
}

// --- What a change makes of the chapter's layout ---

TEST_F(LayoutStoresTest, TakingTheFontInEffectLaysNothingOutAnew) {
  setGlobalCardFont("Global");
  for (const auto mode : {CrossPointSettings::PUBLISHER_FONTS_OFF, CrossPointSettings::PUBLISHER_FONTS_BODY}) {
    SETTINGS.publisherFonts = mode;
    for (const int8_t id : {int8_t{0}, add("P", cardFont("Theirs"))}) {
      open({}, id);
      LaidOutWith before = laidOut();
      apply(change(LayoutScope::ThisBook));
      EXPECT_EQ(relayout(before), Relayout::None) << int{mode} << ", profile " << int{id};
      // With a value pressed at once: the page alone tells it from the one before.
      open({}, id);
      before = laidOut();
      ReaderLayoutChange made = change(LayoutScope::ThisBook, bits(Control::Size));
      made.values.fontSize = 18;
      apply(made);
      EXPECT_EQ(relayout(before), Relayout::PageFirst) << int{mode} << ", profile " << int{id};
    }
  }
}

TEST_F(LayoutStoresTest, TheDarknessLaysNothingOutAnew) {
  open({});
  const LaidOutWith before = laidOut();
  ReaderLayoutChange made = change(LayoutScope::AllBooks, bits(Control::Darkness));
  made.values.textDarkness = CrossPointSettings::DARKNESS_LIGHT;
  apply(made);
  EXPECT_EQ(relayout(before), Relayout::None);
}

TEST_F(LayoutStoresTest, WhatTheTabDoesNotShowLaysOutAnew) {
  // A font of the book's own given up: its language's may stand in now.
  setGlobalCardFont("Global");
  open(cardFont("Global"));
  LaidOutWith before = laidOut();
  apply(change(LayoutScope::AllBooks));
  EXPECT_EQ(relayout(before), Relayout::Chapter);

  // The language's font gives way to one of the book's own of the same name as the settings'.
  languageFontStandsIn = true;
  open({});
  before = laidOut();
  apply(change(LayoutScope::ThisBook, kFont), {-1, "Global"});
  EXPECT_EQ(relayout(before), Relayout::Chapter);
  languageFontStandsIn = false;

  // Body Text and All Text are one to the tab.
  SETTINGS.publisherFonts = CrossPointSettings::PUBLISHER_FONTS_BODY;
  open({});
  before = laidOut();
  apply(change(LayoutScope::ThisBook, kFont));
  EXPECT_EQ(relayout(before), Relayout::Chapter);

  // The profile's other values.
  open({}, add("P", only(Field::BionicReading)));
  before = laidOut();
  apply(change(LayoutScope::AllBooks));
  EXPECT_EQ(relayout(before), Relayout::Chapter);
}

// The settings before are read as they are now, unless they were noted.
TEST_F(LayoutStoresTest, BodyTextMadeAllTextForAllBooksLaysOutAnew) {
  SETTINGS.publisherFonts = CrossPointSettings::PUBLISHER_FONTS_BODY;
  open({});
  LaidOutWith before = laidOut();
  apply(change(LayoutScope::AllBooks, kFont));
  ASSERT_EQ(SETTINGS.publisherFonts, CrossPointSettings::PUBLISHER_FONTS_ALL);
  EXPECT_EQ(relayout(before), Relayout::Chapter);

  // With a size of the same press: not the page alone, which could not tell the two apart.
  SETTINGS.publisherFonts = CrossPointSettings::PUBLISHER_FONTS_BODY;
  open({});
  before = laidOut();
  ReaderLayoutChange made = change(LayoutScope::AllBooks, bits(Control::Size) | kFont);
  made.values.fontSize = 18;
  apply(made);
  EXPECT_EQ(relayout(before), Relayout::Chapter);
}

// The page laid out alone is told from the one before by the tab's values, where all the book's own fonts are font 0.
TEST_F(LayoutStoresTest, ThePageComesFirstOnlyWhereTheTabTellsTheLayoutsApart) {
  // One family for another.
  open({});
  LaidOutWith before = laidOut();
  apply(change(LayoutScope::AllBooks, kFont), {CrossPointSettings::NOTOSANS, ""});
  EXPECT_EQ(relayout(before), Relayout::PageFirst);

  // From a family to the book's own fonts.
  open({});
  before = laidOut();
  apply(change(LayoutScope::AllBooks, kFont));
  EXPECT_EQ(relayout(before), Relayout::Chapter);

  // From them to a family of the book's own, which switches off more than them.
  open({});
  before = laidOut();
  apply(change(LayoutScope::ThisBook, kFont), {-1, "Mine"});
  EXPECT_EQ(relayout(before), Relayout::Chapter);
}

// --- A font that waits for the bars to close (X3, X4) ---

TEST_F(LayoutStoresTest, AHeldFontKeepsThePageInTheProfilesFontForAllBooks) {
  setGlobalCardFont("Global");
  open({}, add("P", cardFont("Theirs")));
  ReaderLayoutChange made = change(LayoutScope::AllBooks, bits(Control::Size) | kFont);
  made.values.fontSize = 18;
  made.fontHeld = true;

  for (int press = 0; press < 2; ++press) {
    const LayoutStores stores = apply(made, {-1, "Pressed"});
    EXPECT_EQ(stores.globals.sdFontFamilyOverride, "");
    EXPECT_EQ(stores.globals.publisherFontsOverride, -1);
    EXPECT_STREQ(SETTINGS.sdFontFamilyName, "Global");
    EXPECT_EQ(SETTINGS.fontPointSize, 18);
    EXPECT_EQ(cardFontDrawn(), "Theirs");
    EXPECT_EQ(book.profileId, 0);
  }

  made.fontHeld = false;
  apply(made, {-1, "Pressed"});
  EXPECT_STREQ(SETTINGS.sdFontFamilyName, "Pressed");
  EXPECT_FALSE(book.hasOwnFont());
  EXPECT_EQ(book.own.publisherFontsOverride, -1);
}

// Nothing but the scope pressed: the global font is on show and waits.
TEST_F(LayoutStoresTest, TheGlobalFontComesWhenTheBarsClose) {
  setGlobalCardFont("Global");
  open({}, add("P", cardFont("Theirs")));
  ReaderLayoutChange made = change(LayoutScope::AllBooks);
  made.fontHeld = true;
  EXPECT_FALSE(apply(made).writeGlobals);
  EXPECT_EQ(cardFontDrawn(), "Theirs");
  made.fontHeld = false;
  EXPECT_FALSE(apply(made).writeGlobals);
  EXPECT_FALSE(book.hasOwnFont());
  EXPECT_EQ(cardFontDrawn(), "Global");
}

TEST_F(LayoutStoresTest, AHeldFontKeepsTheProfilesPublisherFonts) {
  open({}, add("P", only(Field::PublisherFonts)));
  ReaderLayoutChange made = change(LayoutScope::AllBooks);
  made.fontHeld = true;
  apply(made);
  EXPECT_EQ(book.publisherFonts(), only(Field::PublisherFonts).publisherFontsOverride);
  EXPECT_FALSE(book.hasOwnFont());
}

TEST_F(LayoutStoresTest, AHeldFontIsNotWrittenToTheProfile) {
  open({}, add("P", cardFont("Theirs")));
  ReaderLayoutChange made = change(LayoutScope::Profile, bits(Control::Size) | kFont);
  made.values.fontSize = 18;
  made.fontHeld = true;
  apply(made, {-1, "Pressed"});
  EXPECT_EQ(storedProfile().sdFontFamilyOverride, "Theirs");
  EXPECT_EQ(storedProfile().fontSizeOverride, 18);
  // The profile's font is the page's already: the book needs none of its own for it.
  EXPECT_FALSE(book.hasOwnFont());

  made.fontHeld = false;
  apply(made, {-1, "Pressed"});
  EXPECT_EQ(storedProfile().sdFontFamilyOverride, "Pressed");
  EXPECT_FALSE(book.hasOwnFont());
}

TEST_F(LayoutStoresTest, AHeldFontWithTheFontAloneWritesNothing) {
  open({}, add("P", only(Field::LineSpacing)));
  for (const LayoutScope scope : {LayoutScope::Profile, LayoutScope::AllBooks}) {
    ReaderLayoutChange made = change(scope, kFont);
    made.fontHeld = true;
    const LayoutStores stores = apply(made, {-1, "Pressed"});
    EXPECT_FALSE(stores.writeProfile);
    EXPECT_FALSE(stores.writeGlobals);
  }
}

TEST_F(LayoutStoresTest, AHeldFontForThisBookLeavesItsOwnUntilTheBarsClose) {
  open(cardFont("Mine"));
  ReaderLayoutChange made = change(LayoutScope::ThisBook, bits(Control::Size) | kFont);
  made.fontHeld = true;
  apply(made, {-1, "Pressed"});
  EXPECT_EQ(cardFontDrawn(), "Mine");
  made.fontHeld = false;
  apply(made, {-1, "Pressed"});
  EXPECT_EQ(cardFontDrawn(), "Pressed");
}

TEST_F(LayoutStoresTest, AHeldFontLeavesTheLanguagesStandingIn) {
  languageFontStandsIn = true;
  setGlobalCardFont("Global");
  open({}, add("P", cardFont("Theirs")));
  ReaderLayoutChange made = change(LayoutScope::AllBooks);
  made.fontHeld = true;
  apply(made);
  EXPECT_FALSE(book.hasOwnFont());
}

// The book's font was held while the tab went on: This book takes the font on show, by its real value.
TEST_F(LayoutStoresTest, AFontOfTheScopeBeforeBecomesTheBooksByItsRealValue) {
  SETTINGS.publisherFonts = CrossPointSettings::PUBLISHER_FONTS_ALL;
  setGlobalCardFont("Global");
  for (const int8_t id : {int8_t{0}, add("P", cardFont("Theirs")), add("Q", only(Field::PublisherFonts))}) {
    open(cardFont("Mine"), id);
    ReaderLayoutChange made = change(LayoutScope::ThisBook, bits(Control::Size));
    made.fontOfBase = true;
    made.fontHeld = true;
    apply(made);
    EXPECT_EQ(cardFontDrawn(), "Mine");
    made.fontHeld = false;
    const LayoutStores stores = apply(made);
    EXPECT_EQ(stores.own.publisherFontsOverride, offered.settings.publisherFonts());
    EXPECT_FALSE(book.hasOwnFont());
    EXPECT_EQ(stores.own.fontSizeOverride, made.values.fontSize);
  }

  // Publisher Fonts off: the family. A profile's comes before the settings'.
  SETTINGS.publisherFonts = CrossPointSettings::PUBLISHER_FONTS_OFF;
  for (const int8_t id : {int8_t{0}, add("R", cardFont("Theirs"))}) {
    open(cardFont("Mine"), id);
    ReaderLayoutChange made = change(LayoutScope::ThisBook);
    made.fontOfBase = true;
    EXPECT_EQ(apply(made).own.sdFontFamilyOverride, id == 0 ? "Global" : "Theirs");
  }

  // Where the language's font stands in for it, one of the book's own would take that away.
  languageFontStandsIn = true;
  open(cardFont("Mine"));
  ReaderLayoutChange made = change(LayoutScope::ThisBook);
  made.fontOfBase = true;
  apply(made);
  EXPECT_FALSE(book.hasOwnFont());
  EXPECT_EQ(book.own.publisherFontsOverride, -1);
}

// --- The tab from the bars' opening to their close ---

// The bars over a book: each press does what the reader does with it, once the bars showing it are painted, or before
// (`quick`).
class LayoutTabTest : public LayoutStoresTest {
 protected:
  void openBars(const bool waits) {
    const LayoutScope scope = firstScope(book);
    tab.open(scope, scope == LayoutScope::AllBooks ? shownOf({}) : shown(), shown().font, waits, book.own);
    owed = false;
  }

  void goIn(const ReaderLayoutChange& made) {
    owed = false;
    apply(made, fontOf(made.values.font), tab.fontAtEntry());
    tab.applied(shown().font);
  }
  void painted() {
    if (owed) goIn(tab.live());
  }

  void pressSize(const bool quick = false) {
    owed |= tab.press(Control::Size, +1, ReaderSizeList::builtin());
    if (!quick) painted();
  }
  void pressFont(const bool quick = false) {
    owed |= tab.pressFont(static_cast<uint8_t>((tab.change.values.font + 1) % kFonts));
    if (!quick) painted();
  }
  // Until `card` is on show, "" for the book's own fonts.
  void pressFontTo(const char* card, const bool quick = false) {
    const uint8_t wanted = card[0] == '\0' ? uint8_t{0} : optionOf(-1, card);
    do {
      pressFont(quick);
    } while (tab.change.values.font != wanted);
  }
  // Round all the fonts, back to the one on show.
  void pressRound(const bool quick = false) {
    for (uint8_t i = 0; i < kFonts; ++i) pressFont(quick);
  }
  void pressScope(const bool quick = false) {
    const bool hasProfile = offered.settings.profileId != 0;
    if (owed && tab.appliesBeforeNextScope(hasProfile)) painted();
    tab.enterNextScope(hasProfile, shownOf({}), shownOf(offered.settings));
    owed = true;
    if (!quick) painted();
  }
  void close() {
    if (tab.owedAtClose()) {
      goIn(tab.change);
    } else {
      painted();
    }
  }
  // The bars are taken down without their result (another screen, the book closed): what they show goes in after them.
  void takeDown() {
    ReaderLayout::TabState left = tab;
    tab = {};
    if (owed || left.owedAtClose()) apply(left.change, fontOf(left.change.values.font), left.fontAtEntry());
    owed = false;
  }

  // What the scopes start with: Body Text over a card font, over a built-in family that draws should that not load.
  static void setGlobalFonts() {
    SETTINGS.publisherFonts = CrossPointSettings::PUBLISHER_FONTS_BODY;
    SETTINGS.fontFamily = CrossPointSettings::SERIF;
    setGlobalCardFont("Global");
  }
  static void expectGlobalFonts() {
    EXPECT_EQ(SETTINGS.publisherFonts, CrossPointSettings::PUBLISHER_FONTS_BODY);
    EXPECT_EQ(SETTINGS.fontFamily, CrossPointSettings::SERIF);
    EXPECT_STREQ(SETTINGS.sdFontFamilyName, "Global");
  }
  // The profile "P" with `values`, whatever it had.
  int8_t profileWith(const BookReaderOverrides& values) {
    for (const ReadingProfile& known : profiles.all()) {
      if (known.name != "P") continue;
      ReadingProfile changed = known;
      changed.values = values;
      EXPECT_EQ(profiles.update(changed), ReadingProfiles::Change::Ok);
      return static_cast<int8_t>(changed.id);
    }
    return add("P", values);
  }
  void expectOwnFont(const BookReaderOverrides& wanted) const {
    EXPECT_EQ(book.own.fontFamilyOverride, wanted.fontFamilyOverride);
    EXPECT_EQ(book.own.sdFontFamilyOverride, wanted.sdFontFamilyOverride);
    EXPECT_EQ(book.own.publisherFontsOverride, wanted.publisherFontsOverride);
  }

  static constexpr bool kQuick = true;
  // The two kinds of board (openBars()), and how fast the presses come.
  struct Case {
    bool waits;
    bool quick;
    std::string name() const { return std::string(waits ? "X3" : "S3") + (quick ? ", quick" : ""); }
  };
  static constexpr Case kCases[] = {{false, false}, {false, true}, {true, false}, {true, true}};

  ReaderLayout::TabState tab;
  bool owed = false;
};

// One press on the font only goes on to the next: a round of them chooses nothing, whether a font waits for the bars to
// close (X3, X4) or goes in at each press.
TEST_F(LayoutTabTest, ARoundOfTheFontsForAllBooksChangesNothing) {
  for (const Case& c : kCases) {
    SCOPED_TRACE(c.name());
    setGlobalFonts();
    open({});
    openBars(c.waits);
    pressRound(c.quick);
    close();
    expectGlobalFonts();
    EXPECT_EQ(book.own, BookReaderOverrides{});
  }
}

TEST_F(LayoutTabTest, ARoundOfTheFontsLeavesTheLanguagesFontStandingIn) {
  setGlobalCardFont("Global");
  languageFontStandsIn = true;
  for (const Case& c : kCases) {
    SCOPED_TRACE(c.name());
    open(only(Field::LineSpacing));
    openBars(c.waits);
    ASSERT_EQ(tab.change.scope, LayoutScope::ThisBook);
    pressRound(c.quick);
    close();
    expectOwnFont({});
  }
}

// The language's font draws the book again, which the tab's values do not tell: the page cannot come first.
TEST_F(LayoutTabTest, TheLanguagesFontBackLaysTheChapterOutAnew) {
  setGlobalCardFont("Global");
  languageFontStandsIn = true;
  open(only(Field::LineSpacing));
  openBars(false);
  for (uint8_t i = 1; i < kFonts; ++i) pressFont();
  ASSERT_TRUE(book.hasOwnFont());
  const LaidOutWith before{book, shown(), book.publisherFonts(), /*languageFontStandsIn=*/false};
  pressFont();
  EXPECT_FALSE(book.hasOwnFont());
  EXPECT_EQ(relayout(before), Relayout::Chapter);
}

// The book has values of its own without a font among them, and is drawn as it was.
TEST_F(LayoutTabTest, ARoundOfTheFontsGivesTheBookNoFont) {
  setGlobalCardFont("Global");
  for (const int8_t id : {int8_t{0}, profileWith(cardFont("Theirs"))}) {
    for (const Case& c : kCases) {
      SCOPED_TRACE(c.name() + ", profile " + std::to_string(id));
      open(only(Field::LineSpacing), id);
      openBars(c.waits);
      ASSERT_EQ(tab.change.scope, LayoutScope::ThisBook);
      const LaidOutWith before = laidOut();
      pressRound(c.quick);
      close();
      expectOwnFont({});
      EXPECT_EQ(cardFontDrawn(), id == 0 ? "Global" : "Theirs");
      EXPECT_EQ(relayout(before), Relayout::None);
    }
  }
}

TEST_F(LayoutTabTest, ARoundOfTheFontsKeepsTheBooksOwn) {
  setGlobalCardFont("Global");
  BookReaderOverrides bodyText;
  bodyText.publisherFontsOverride = CrossPointSettings::PUBLISHER_FONTS_BODY;
  BookReaderOverrides both = cardFont("Mine");
  both.publisherFontsOverride = CrossPointSettings::PUBLISHER_FONTS_ACCENTS;
  for (const BookReaderOverrides& own : {cardFont("Mine"), bodyText, both, only(Field::FontFamily)}) {
    for (const Case& c : kCases) {
      SCOPED_TRACE(c.name() + ", font " + own.sdFontFamilyOverride + std::to_string(own.publisherFontsOverride));
      open(own);
      openBars(c.waits);
      pressRound(c.quick);
      close();
      expectOwnFont(own);
    }
  }
}

TEST_F(LayoutTabTest, ARoundOfTheFontsPutsNoFontInTheProfile) {
  setGlobalCardFont("Global");
  BookReaderOverrides bodyText = cardFont("Theirs");
  bodyText.publisherFontsOverride = CrossPointSettings::PUBLISHER_FONTS_BODY;
  for (const BookReaderOverrides& values : {only(Field::LineSpacing), cardFont("Theirs"), bodyText}) {
    for (const Case& c : kCases) {
      SCOPED_TRACE(c.name() + ", font " + values.sdFontFamilyOverride + std::to_string(values.publisherFontsOverride));
      open({}, profileWith(values));
      openBars(c.waits);
      ASSERT_EQ(tab.change.scope, LayoutScope::Profile);
      pressRound(c.quick);
      close();
      EXPECT_EQ(storedProfile(), values);
      EXPECT_FALSE(book.hasOwnFont());
    }
  }
}

// The tab shows the settings' font in place of one that is not on the card, and comes round to that.
TEST_F(LayoutTabTest, ARoundOfTheFontsKeepsTheNameOfOneThatIsNotOnTheCard) {
  setGlobalCardFont("Global");
  familyOnCard = [](const char* const name) { return std::string_view(name) != "Gone"; };
  for (const Case& c : kCases) {
    SCOPED_TRACE(c.name());
    open({}, profileWith(cardFont("Gone")));
    openBars(c.waits);
    ASSERT_EQ(tab.change.values.font, optionOf(-1, "Global"));
    pressRound(c.quick);
    close();
    EXPECT_EQ(storedProfile(), cardFont("Gone"));
  }
}

// Only the font goes back.
TEST_F(LayoutTabTest, ASizePressedOnTheWayRoundStays) {
  const auto roundWithASize = [&](const bool waits) {
    openBars(waits);
    const uint8_t before = tab.change.values.fontSize;
    pressFont();
    pressFont();
    pressSize();
    for (uint8_t i = 2; i < kFonts; ++i) pressFont();
    close();
    EXPECT_GT(tab.change.values.fontSize, before);
    EXPECT_EQ(shown().fontSize, tab.change.values.fontSize);
  };
  for (const bool waits : {false, true}) {
    SCOPED_TRACE(waits ? "X3" : "S3");
    setGlobalFonts();
    open({});
    roundWithASize(waits);
    EXPECT_EQ(SETTINGS.fontPointSize, tab.change.values.fontSize);
    expectGlobalFonts();

    setGlobalFonts();
    open({}, profileWith(only(Field::LineSpacing)));
    roundWithASize(waits);
    BookReaderOverrides sized = only(Field::LineSpacing);
    sized.fontSizeOverride = static_cast<int8_t>(tab.change.values.fontSize);
    EXPECT_EQ(storedProfile(), sized);

    open(cardFont("Mine"));
    roundWithASize(waits);
    EXPECT_EQ(book.own.fontSizeOverride, tab.change.values.fontSize);
    expectOwnFont(cardFont("Mine"));

    languageFontStandsIn = true;
    open(only(Field::LineSpacing));
    roundWithASize(waits);
    EXPECT_EQ(book.own.fontSizeOverride, tab.change.values.fontSize);
    expectOwnFont({});
    languageFontStandsIn = false;
  }
}

// Each scope starts with the font it has when "Applies to" comes to it.
TEST_F(LayoutTabTest, ARoundOfTheFontsInTheNextScopeChangesNothingThere) {
  for (const bool quickScope : {false, true}) {
    for (const Case& c : kCases) {
      SCOPED_TRACE(c.name() + (quickScope ? ", quick scope" : ""));
      setGlobalFonts();
      open(cardFont("Mine"), profileWith(only(Field::LineSpacing)));
      openBars(c.waits);
      pressScope(quickScope);
      ASSERT_EQ(tab.change.scope, LayoutScope::AllBooks);
      pressRound(c.quick);
      pressScope(quickScope);
      ASSERT_EQ(tab.change.scope, LayoutScope::Profile);
      pressRound(c.quick);
      close();
      expectGlobalFonts();
      EXPECT_EQ(storedProfile(), only(Field::LineSpacing));
      EXPECT_FALSE(book.hasOwnFont());
    }
  }
}

// This book takes the font of the scope before, by its real value: that is the one a round comes back to.
TEST_F(LayoutTabTest, ARoundOfTheFontsKeepsWhatTheScopeBeforeGaveTheBook) {
  BookReaderOverrides accents;
  accents.publisherFontsOverride = CrossPointSettings::PUBLISHER_FONTS_ACCENTS;
  BookReaderOverrides theirs = cardFont("Theirs");
  theirs.publisherFontsOverride = CrossPointSettings::PUBLISHER_FONTS_OFF;
  BookReaderOverrides bodyText;
  bodyText.publisherFontsOverride = CrossPointSettings::PUBLISHER_FONTS_BODY;
  const struct {
    int8_t profile;
    const BookReaderOverrides& given;
  } scopesBefore[] = {{0, bodyText}, {add("Accents", accents), accents}, {add("Font", theirs), theirs}};
  for (const auto& before : scopesBefore) {
    for (const bool quickScope : {false, true}) {
      for (const Case& c : kCases) {
        SCOPED_TRACE(c.name() + (quickScope ? ", quick scope" : "") + ", profile " + std::to_string(before.profile));
        setGlobalFonts();
        open(cardFont("Mine"), before.profile);
        openBars(c.waits);
        do {
          pressScope(quickScope);
        } while (tab.change.scope != LayoutScope::ThisBook);
        pressRound(c.quick);
        close();
        expectOwnFont(before.given);
      }
    }
  }
}

TEST_F(LayoutTabTest, TwoRoundsOfTheFontsChangeNothingEither) {
  for (const Case& c : kCases) {
    SCOPED_TRACE(c.name());
    const auto twoRounds = [&] {
      openBars(c.waits);
      pressRound(c.quick);
      pressRound(c.quick);
      close();
    };
    setGlobalFonts();
    open({});
    twoRounds();
    expectGlobalFonts();

    setGlobalFonts();
    open({}, profileWith(only(Field::LineSpacing)));
    twoRounds();
    EXPECT_EQ(storedProfile(), only(Field::LineSpacing));

    open(cardFont("Mine"));
    twoRounds();
    expectOwnFont(cardFont("Mine"));
  }
}

// Its last press is not painted yet, and another screen opens or the book closes.
TEST_F(LayoutTabTest, ARoundOfTheFontsEndsWhereTheBarsAreTakenDown) {
  for (const bool waits : {false, true}) {
    SCOPED_TRACE(waits ? "X3" : "S3");
    const auto roundCutOff = [&] {
      openBars(waits);
      for (uint8_t i = 1; i < kFonts; ++i) pressFont();
      pressFont(kQuick);
      takeDown();
    };
    setGlobalFonts();
    open({});
    roundCutOff();
    expectGlobalFonts();

    setGlobalFonts();
    open({}, profileWith(only(Field::LineSpacing)));
    roundCutOff();
    EXPECT_EQ(storedProfile(), only(Field::LineSpacing));

    open(only(Field::LineSpacing));
    roundCutOff();
    expectOwnFont({});
  }
}

// The size makes every value on show the book's, the font among them: the next round takes that back, too.
TEST_F(LayoutTabTest, ASizeBetweenTwoRoundsLeavesTheBookWithoutAFont) {
  setGlobalCardFont("Global");
  open(only(Field::LineSpacing));
  openBars(false);
  pressRound();
  pressSize();
  EXPECT_EQ(book.own.sdFontFamilyOverride, "Global");
  pressRound();
  close();
  expectOwnFont({});
  EXPECT_EQ(book.own.fontSizeOverride, tab.change.values.fontSize);
}

// Any other font than the one the scope was entered with is a choice, and the one it is entered with the next time.
TEST_F(LayoutTabTest, AFontAfterARoundIsChosen) {
  for (const Case& c : kCases) {
    SCOPED_TRACE(c.name());
    setGlobalFonts();
    open({}, profileWith(only(Field::LineSpacing)));
    openBars(c.waits);
    pressRound(c.quick);
    pressFontTo("Pressed", c.quick);
    close();
    EXPECT_EQ(storedProfile().sdFontFamilyOverride, "Pressed");
    EXPECT_EQ(storedProfile().publisherFontsOverride, CrossPointSettings::PUBLISHER_FONTS_OFF);

    setGlobalFonts();
    open({});
    openBars(c.waits);
    pressRound(c.quick);
    pressFontTo("Pressed", c.quick);
    close();
    EXPECT_STREQ(SETTINGS.sdFontFamilyName, "Pressed");
    openBars(c.waits);
    pressRound(c.quick);
    close();
    EXPECT_STREQ(SETTINGS.sdFontFamilyName, "Pressed");
    EXPECT_EQ(SETTINGS.publisherFonts, CrossPointSettings::PUBLISHER_FONTS_OFF);
  }
}

TEST_F(LayoutTabTest, AChosenFontIsTheOneItsScopeIsEnteredWithNext) {
  for (const Case& c : kCases) {
    SCOPED_TRACE(c.name());
    setGlobalFonts();
    open({});
    openBars(c.waits);
    pressFontTo("Pressed", c.quick);
    if (c.waits) {
      // With the scope it would go to the book: all books have it once the bars close.
      close();
      openBars(c.waits);
    }
    pressScope();
    pressScope();
    ASSERT_EQ(tab.change.scope, LayoutScope::AllBooks);
    pressRound(c.quick);
    close();
    EXPECT_STREQ(SETTINGS.sdFontFamilyName, "Pressed");
    EXPECT_EQ(SETTINGS.publisherFonts, CrossPointSettings::PUBLISHER_FONTS_OFF);
  }
}

// The book's own font comes by on the way round, and is the one its page is held in.
TEST_F(LayoutTabTest, AFontPassedByIsNotTheProfiles) {
  open(cardFont("Mine"), add("P", cardFont("Theirs")));
  openBars(true);
  pressScope();
  pressScope();
  ASSERT_EQ(tab.change.scope, LayoutScope::Profile);
  pressFontTo("Mine");
  EXPECT_EQ(storedProfile().sdFontFamilyOverride, "Theirs");
  pressFontTo("Pressed");
  pressScope();
  close();
  EXPECT_EQ(storedProfile().sdFontFamilyOverride, "Theirs");
  EXPECT_EQ(book.own.sdFontFamilyOverride, "Pressed");
}

TEST_F(LayoutTabTest, TheHeldFontChosenForAllBooksIsStoredAtTheClose) {
  setGlobalCardFont("Global");
  open(cardFont("Mine"));
  openBars(true);
  pressScope();
  pressFontTo("Mine");
  EXPECT_STREQ(SETTINGS.sdFontFamilyName, "Global");
  close();
  EXPECT_STREQ(SETTINGS.sdFontFamilyName, "Mine");
  EXPECT_FALSE(book.hasOwnFont());
}

TEST_F(LayoutTabTest, TheHeldFontChosenForTheProfileIsStoredAtTheClose) {
  open(cardFont("Mine"), add("P", cardFont("Theirs")));
  openBars(true);
  pressScope();
  pressScope();
  pressFontTo("Mine");
  EXPECT_EQ(storedProfile().sdFontFamilyOverride, "Theirs");
  close();
  EXPECT_EQ(storedProfile().sdFontFamilyOverride, "Mine");
  EXPECT_FALSE(book.hasOwnFont());
}

// All books and back, with nothing pressed: the values on show are the book's, on every board.
TEST_F(LayoutTabTest, ThisBookTakesTheFontOnShow) {
  setGlobalCardFont("Global");
  for (const bool waits : {false, true}) {
    open(cardFont("Mine"));
    openBars(waits);
    pressScope();
    pressScope();
    ASSERT_EQ(tab.change.scope, LayoutScope::ThisBook);
    close();
    EXPECT_EQ(book.own.sdFontFamilyOverride, "Global") << "waits " << waits;
    EXPECT_EQ(book.value(Field::FontSize), SETTINGS.fontPointSize);
  }
}

// Two presses on the scope within one refresh: This book takes the profile's Body Text, not all books' All Text.
TEST_F(LayoutTabTest, ThisBookTakesWhatTheScopeBeforeGaveIt) {
  BookReaderOverrides bodyText;
  bodyText.publisherFontsOverride = CrossPointSettings::PUBLISHER_FONTS_BODY;
  const int8_t id = add("P", bodyText);
  for (const bool waits : {false, true}) {
    SETTINGS.publisherFonts = CrossPointSettings::PUBLISHER_FONTS_ALL;
    open({}, id);
    openBars(waits);
    pressScope();
    pressScope();
    ASSERT_EQ(tab.change.scope, LayoutScope::AllBooks);
    pressScope(kQuick);
    pressScope(kQuick);
    ASSERT_EQ(tab.change.scope, LayoutScope::ThisBook);
    close();
    EXPECT_EQ(book.own.publisherFontsOverride, CrossPointSettings::PUBLISHER_FONTS_BODY) << "waits " << waits;

    // Without a profile it is all books that come before.
    open(bodyText);
    openBars(waits);
    pressScope(kQuick);
    pressScope(kQuick);
    ASSERT_EQ(tab.change.scope, LayoutScope::ThisBook);
    close();
    EXPECT_EQ(book.own.publisherFontsOverride, CrossPointSettings::PUBLISHER_FONTS_ALL) << "waits " << waits;
  }
}

// The text size under "Book Fonts" steps through the sizes of the font the book then has behind them.
TEST_F(LayoutTabTest, TheFontBehindTheBooksOwnIsTheOneOfTheScope) {
  const int8_t card = add("Card", cardFont("Theirs"));
  const int8_t builtIn = add("Built in", only(Field::FontFamily));
  const int8_t noFont = add("No font", only(Field::LineSpacing));
  const struct {
    int8_t profile;
    LayoutScope scope;
    const char* font;
  } cases[] = {
      {card, LayoutScope::ThisBook, "Theirs"},  {card, LayoutScope::AllBooks, "Global"},
      {card, LayoutScope::Profile, "Theirs"},   {builtIn, LayoutScope::ThisBook, ""},
      {builtIn, LayoutScope::Profile, ""},      {noFont, LayoutScope::ThisBook, "Global"},
      {noFont, LayoutScope::Profile, "Global"}, {0, LayoutScope::ThisBook, "Global"},
      {0, LayoutScope::AllBooks, "Global"},
  };
  for (const bool waits : {false, true}) {
    for (const auto& c : cases) {
      SCOPED_TRACE("profile " + std::to_string(c.profile) + ", scope " + std::to_string(static_cast<int>(c.scope)));
      setGlobalCardFont("Global");
      SETTINGS.publisherFonts = CrossPointSettings::PUBLISHER_FONTS_OFF;
      open({}, c.profile);
      openBars(waits);
      while (tab.change.scope != c.scope) pressScope();
      pressFontTo("", kQuick);
      EXPECT_STREQ(baseCardFont(tab.change.scope, offered), c.font);
      close();
      EXPECT_EQ(shown().font, 0);
      EXPECT_STREQ(book.baseSdFontFamily(), c.font);
    }
  }
}

// A font passed by while the bars showing the new scope were painted: the scope went in with the page's font held.
TEST_F(LayoutTabTest, TheScopeIsSettledAtTheCloseAfterAFontPassedBy) {
  setGlobalCardFont("Theirs");
  open({}, add("P", cardFont("Theirs")));
  openBars(true);
  pressScope();
  pressScope(kQuick);
  ASSERT_EQ(tab.change.scope, LayoutScope::AllBooks);
  pressFontTo("Global", kQuick);
  painted();
  EXPECT_EQ(cardFontDrawn(), "Theirs");
  pressFontTo("Theirs");
  close();
  EXPECT_FALSE(book.hasOwnFont());
  EXPECT_EQ(book.own.publisherFontsOverride, -1);
  EXPECT_STREQ(SETTINGS.sdFontFamilyName, "Theirs");
}

}  // namespace
