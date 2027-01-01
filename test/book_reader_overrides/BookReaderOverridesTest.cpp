#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "BookReaderOverrides.h"
#include "CrossPointSettings.h"
#include "Epub/LineSpacing.h"
#include "Epub/TextSpacing.h"

using Field = BookReaderOverrides::Field;

namespace {
const BookReaderOverrides::Numbering kCurrent = BookReaderOverrides::current();
}

TEST(BookReaderOverrides, ANewBookFollowsEverySetting) {
  const BookReaderOverrides overrides;
  EXPECT_FALSE(overrides.any());
  for (uint8_t i = 0; i < BookReaderOverrides::kFieldCount; ++i) {
    EXPECT_EQ(overrides.get(static_cast<Field>(i)), -1) << "field " << int{i};
  }
}

TEST(BookReaderOverrides, EveryFieldReadsBackWhatWasStored) {
  for (uint8_t i = 0; i < BookReaderOverrides::kFieldCount; ++i) {
    const auto field = static_cast<Field>(i);
    // 1 is a valid value of every field but the size, a point size, and the margin, in pixels.
    int value = 1;
    if (field == Field::FontSize) value = CrossPointSettings::DEFAULT_FONT_POINT_SIZE;
    if (field == Field::MarginHorizontal) value = CrossPointSettings::SCREEN_MARGIN_MIN + 5;
    BookReaderOverrides overrides;
    overrides.setFromStored(field, value, kCurrent);
    EXPECT_EQ(overrides.get(field), value) << "field " << int{i};
    EXPECT_TRUE(overrides.any());
  }
}

TEST(BookReaderOverrides, AMarginOutsideTheSettingsRangeFollowsTheSetting) {
  BookReaderOverrides overrides;
  overrides.setFromStored(Field::MarginHorizontal, CrossPointSettings::SCREEN_MARGIN_MIN - 1, kCurrent);
  EXPECT_EQ(overrides.get(Field::MarginHorizontal), -1);
  overrides.setFromStored(Field::MarginHorizontal, CrossPointSettings::SCREEN_MARGIN_MAX + 1, kCurrent);
  EXPECT_EQ(overrides.get(Field::MarginHorizontal), -1);
  overrides.setFromStored(Field::MarginHorizontal, CrossPointSettings::SCREEN_MARGIN_MAX, kCurrent);
  EXPECT_EQ(overrides.get(Field::MarginHorizontal), CrossPointSettings::SCREEN_MARGIN_MAX);
}

TEST(BookReaderOverrides, ValuesAFieldCannotHaveFollowTheSetting) {
  BookReaderOverrides overrides;
  overrides.setFromStored(Field::Hyphenation, 2, kCurrent);
  overrides.setFromStored(Field::ImageRendering, CrossPointSettings::IMAGE_RENDERING_COUNT, kCurrent);
  overrides.setFromStored(Field::PublisherFonts, -7, kCurrent);
  overrides.setFromStored(Field::FontSize, 0, kCurrent);
  overrides.setFromStored(Field::LineSpacing, 200, kCurrent);
  EXPECT_FALSE(overrides.any());
}

TEST(BookReaderOverrides, TheSpacingsKeepEveryStepAndNoOther) {
  const struct {
    Field field;
    uint8_t steps;
  } spacings[] = {{Field::WordSpacing, kWordSpacingSteps}, {Field::CharacterSpacing, kLetterSpacingSteps}};
  for (const auto& [field, steps] : spacings) {
    for (int step = 0; step < steps; ++step) {
      BookReaderOverrides overrides;
      overrides.setFromStored(field, step, kCurrent);
      EXPECT_EQ(overrides.get(field), step);
    }
    BookReaderOverrides overrides;
    overrides.setFromStored(field, steps, kCurrent);
    EXPECT_FALSE(overrides.any()) << "field " << static_cast<int>(field);
  }
}

// Off, Fast and Two-Pass; an override from the switch it was stored 0 or 1, which read as Off and Fast.
TEST(BookReaderOverrides, TextAntiAliasingKeepsEveryMode) {
  for (int value = 0; value < CrossPointSettings::TEXT_AA_COUNT; ++value) {
    BookReaderOverrides overrides;
    overrides.setFromStored(Field::TextAntiAliasing, value, kCurrent);
    EXPECT_EQ(overrides.get(Field::TextAntiAliasing), value);
  }
  BookReaderOverrides overrides;
  overrides.setFromStored(Field::TextAntiAliasing, CrossPointSettings::TEXT_AA_COUNT, kCurrent);
  EXPECT_EQ(overrides.get(Field::TextAntiAliasing), -1);
}

TEST(BookReaderOverrides, AFontSizeIsReadInTheNumberingItWasStoredIn) {
  BookReaderOverrides overrides;
  overrides.setFromStored(Field::FontSize, CrossPointSettings::DEFAULT_FONT_POINT_SIZE, kCurrent);
  EXPECT_EQ(overrides.get(Field::FontSize), CrossPointSettings::DEFAULT_FONT_POINT_SIZE);

  // A file from before point sizes stored a FONT_SIZE rung; it is converted as recent.json converts it.
  const BookReaderOverrides::Numbering legacy{0, kCurrent.lineSpacingOrder};
  overrides.setFromStored(Field::FontSize, 1, legacy);
  EXPECT_EQ(overrides.get(Field::FontSize), static_cast<int8_t>(CrossPointSettings::fontPointSizeFromStored(1, 0)));
  EXPECT_GT(overrides.get(Field::FontSize), 0);
}

TEST(BookReaderOverrides, ALineSpacingStepIsReadInTheNumberingItWasStoredIn) {
  BookReaderOverrides overrides;
  // Before LINE_SPACING_ORDER_VERSION 1, 1 was Normal; in version 1 it was 95%.
  overrides.setFromStored(Field::LineSpacing, 1, BookReaderOverrides::Numbering{kCurrent.fontSizeOrder, 0});
  EXPECT_EQ(overrides.get(Field::LineSpacing), static_cast<int8_t>(LineSpacingStep::Pct100));
  overrides.setFromStored(Field::LineSpacing, 1, BookReaderOverrides::Numbering{kCurrent.fontSizeOrder, 1});
  EXPECT_EQ(overrides.get(Field::LineSpacing), static_cast<int8_t>(LineSpacingStep::Pct95));
  overrides.setFromStored(Field::LineSpacing, 1, kCurrent);
  EXPECT_EQ(overrides.get(Field::LineSpacing), static_cast<int8_t>(LineSpacingStep::Pct85));
}

TEST(BookReaderOverrides, AFamilyByNameWinsOverABuiltInOneWhicheverComesFirst) {
  BookReaderOverrides nameFirst;
  nameFirst.setSdFontFamilyFromStored("Literata");
  nameFirst.setFromStored(Field::FontFamily, 1, kCurrent);
  EXPECT_EQ(nameFirst.get(Field::FontFamily), -1);
  EXPECT_EQ(nameFirst.sdFontFamilyOverride, "Literata");

  BookReaderOverrides builtInFirst;
  builtInFirst.setFromStored(Field::FontFamily, 1, kCurrent);
  builtInFirst.setSdFontFamilyFromStored("Literata");
  EXPECT_EQ(builtInFirst, nameFirst);
}

TEST(BookReaderOverrides, AFamilyByNameAloneIsASettingOfTheBooksOwn) {
  BookReaderOverrides overrides;
  overrides.setSdFontFamilyFromStored("Literata");
  EXPECT_TRUE(overrides.any());
  overrides.setSdFontFamilyFromStored("");
  EXPECT_FALSE(overrides.any());
}

namespace {

// What the codec writes before the values: the two numberings and the count.
std::string encodedWith(const uint8_t count, const int8_t value, const std::string& name) {
  std::string bytes = {static_cast<char>(kCurrent.fontSizeOrder), static_cast<char>(kCurrent.lineSpacingOrder),
                       static_cast<char>(count)};
  bytes.append(count, static_cast<char>(value));
  bytes.push_back(static_cast<char>(name.size()));
  return bytes + name;
}

}  // namespace

TEST(BookReaderOverridesCodec, ReadsBackWhatItAppendedAndSaysHowFarItRead) {
  BookReaderOverrides written;
  written.profileOverride = 7;
  written.hyphenationOverride = 0;
  written.sdFontFamilyOverride = "Literata";
  std::string bytes = "before";
  BookReaderOverridesCodec::append(bytes, written);
  ASSERT_EQ(bytes.substr(0, 6), "before");
  const size_t encoded = bytes.size() - 6;
  bytes += "after";

  BookReaderOverrides read;
  EXPECT_EQ(BookReaderOverridesCodec::read(std::string_view(bytes).substr(6), read), encoded);
  EXPECT_EQ(read, written);
}

TEST(BookReaderOverridesCodec, BytesCutShortAreNotReadAnywhere) {
  const std::string whole = encodedWith(BookReaderOverrides::kFieldCount, 1, "Literata");
  BookReaderOverrides before;
  before.bionicReadingOverride = 0;
  for (size_t length = 0; length < whole.size(); ++length) {
    BookReaderOverrides out = before;
    // A copy of its own, so that a read past the cut leaves the buffer.
    const std::vector<char> cut(whole.begin(), whole.begin() + length);
    EXPECT_EQ(BookReaderOverridesCodec::read({cut.data(), cut.size()}, out), 0u) << "length " << length;
    EXPECT_EQ(out, before) << "length " << length;
  }
}

TEST(BookReaderOverridesCodec, ACountPastTheEndIsCutShort) {
  std::string bytes = encodedWith(BookReaderOverrides::kFieldCount, 1, "");
  bytes[2] = static_cast<char>(255);
  BookReaderOverrides out;
  EXPECT_EQ(BookReaderOverridesCodec::read(bytes, out), 0u);
  EXPECT_FALSE(out.any());
}

TEST(BookReaderOverridesCodec, ANameLongerThanTheSettingsCanHoldIsRefused) {
  BookReaderOverrides out;
  const std::string longest = encodedWith(1, 1, std::string(63, 'a'));
  EXPECT_EQ(BookReaderOverridesCodec::read(longest, out), longest.size());
  EXPECT_EQ(out.sdFontFamilyOverride, std::string(63, 'a'));

  BookReaderOverrides untouched;
  EXPECT_EQ(BookReaderOverridesCodec::read(encodedWith(1, 1, std::string(64, 'a')), untouched), 0u);
  EXPECT_FALSE(untouched.any());
}

TEST(BookReaderOverridesCodec, FieldsOfANewerFirmwareAreSteppedOver) {
  const std::string bytes = encodedWith(BookReaderOverrides::kFieldCount + 3, 0, "Literata");
  BookReaderOverrides out;
  EXPECT_EQ(BookReaderOverridesCodec::read(bytes, out), bytes.size());
  EXPECT_EQ(out.profileOverride, 0);
  EXPECT_EQ(out.sdFontFamilyOverride, "Literata");
}

TEST(BookReaderOverridesCodec, FieldsAnOlderFirmwareDidNotWriteFollowTheSettings) {
  const std::string bytes = encodedWith(1, 1, "");
  BookReaderOverrides out;
  out.profileOverride = 4;
  EXPECT_EQ(BookReaderOverridesCodec::read(bytes, out), bytes.size());
  BookReaderOverrides expected;
  expected.embeddedStyleOverride = 1;
  EXPECT_EQ(out, expected);
}

// A change made to a set that lacks what the book has, onto what the book has.
TEST(BookReaderOverridesTest, OnlyWhatChangedIsTaken) {
  const auto numbering = BookReaderOverrides::current();
  BookReaderOverrides stored;
  stored.setFromStored(Field::FontSize, 14, numbering);
  stored.setFromStored(Field::Hyphenation, 0, numbering);
  stored.setSdFontFamilyFromStored("Literata");

  BookReaderOverrides before;
  BookReaderOverrides after;
  after.setFromStored(Field::Hyphenation, 1, numbering);
  after.setFromStored(Field::GuideDots, 1, numbering);
  stored.takeChanges(before, after);
  EXPECT_EQ(stored.fontSizeOverride, 14);
  EXPECT_EQ(stored.hyphenationOverride, 1);
  EXPECT_EQ(stored.guideDotsOverride, 1);
  EXPECT_EQ(stored.sdFontFamilyOverride, "Literata");

  // A value put back to the global one is a change too.
  before = after;
  after.setFromStored(Field::GuideDots, -1, numbering);
  stored.takeChanges(before, after);
  EXPECT_EQ(stored.guideDotsOverride, -1);
  EXPECT_EQ(stored.hyphenationOverride, 1);
}

TEST(BookReaderOverridesTest, AChangedFontReplacesTheOneOfTheOtherKind) {
  const auto numbering = BookReaderOverrides::current();
  BookReaderOverrides card;
  card.setSdFontFamilyFromStored("Literata");
  BookReaderOverrides builtIn;
  builtIn.setFromStored(Field::FontFamily, 1, numbering);

  BookReaderOverrides stored = card;
  stored.takeChanges({}, builtIn);
  EXPECT_EQ(stored, builtIn);
  stored.takeChanges({}, card);
  EXPECT_EQ(stored, card);
  stored.takeChanges(card, {});
  EXPECT_EQ(stored, BookReaderOverrides{});
}
