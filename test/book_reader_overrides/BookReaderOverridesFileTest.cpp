// BookReaderOverridesFile: a book's own settings in overrides.bin in its cache folder. Runs over a real folder through
// the stdio storage shim.
#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "BookReaderOverrides.h"
#include "CrossPointSettings.h"
#include "Epub/LineSpacing.h"

namespace fs = std::filesystem;
using Field = BookReaderOverrides::Field;
using BookReaderOverridesFile::Loaded;

namespace {

class BookReaderOverridesFileTest : public ::testing::Test {
 protected:
  void SetUp() override {
    const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
    dir_ = (fs::path(BOOK_OVERRIDES_ROOT) / info->name() / "epub_12345").generic_string();
    fs::remove_all(fs::path(dir_).parent_path());
    fs::create_directories(dir_);
  }
  void TearDown() override { fs::remove_all(fs::path(dir_).parent_path()); }

  std::string path(const std::string& suffix = "") const {
    return (fs::path(dir_) / (std::string(BookReaderOverridesFile::kName) + suffix)).generic_string();
  }
  void writeBytes(const std::string& bytes) const { std::ofstream(path(), std::ios::binary) << bytes; }
  std::string readBytes() const {
    std::ifstream in(path(), std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  }

  // A file as a firmware with `count` fields would write it, every value `value`, then the family name.
  static std::string fileWith(const uint8_t count, const int8_t value, const std::string& name = "",
                              const uint8_t fontSizeOrder = CrossPointSettings::FONT_SIZE_ORDER_VERSION) {
    std::string bytes = {'B',
                         'O',
                         1,
                         static_cast<char>(fontSizeOrder),
                         static_cast<char>(LINE_SPACING_ORDER_VERSION),
                         static_cast<char>(count)};
    bytes.append(count, static_cast<char>(value));
    bytes.push_back(static_cast<char>(name.size()));
    bytes += name;
    return bytes;
  }

  static BookReaderOverrides someSettings() {
    BookReaderOverrides overrides;
    const auto numbering = BookReaderOverrides::current();
    overrides.setFromStored(Field::FontSize, CrossPointSettings::DEFAULT_FONT_POINT_SIZE, numbering);
    overrides.setFromStored(Field::LineSpacing, static_cast<int>(LineSpacingStep::Pct120), numbering);
    overrides.setFromStored(Field::Hyphenation, 0, numbering);
    overrides.setFromStored(Field::PublisherFonts, CrossPointSettings::PUBLISHER_FONTS_ALL, numbering);
    overrides.setSdFontFamilyFromStored("Literata");
    return overrides;
  }

  std::string dir_;
};

}  // namespace

TEST_F(BookReaderOverridesFileTest, SavedSettingsReadBack) {
  const BookReaderOverrides saved = someSettings();
  ASSERT_TRUE(BookReaderOverridesFile::save(dir_, saved));
  BookReaderOverrides read;
  ASSERT_EQ(BookReaderOverridesFile::load(dir_, read), Loaded::Yes);
  EXPECT_EQ(read, saved);
  // Nothing of the replace is left beside it.
  EXPECT_FALSE(fs::exists(path(".tmp")));
  EXPECT_FALSE(fs::exists(path(".old")));
}

TEST_F(BookReaderOverridesFileTest, ASecondSaveReplacesTheFirst) {
  ASSERT_TRUE(BookReaderOverridesFile::save(dir_, someSettings()));
  BookReaderOverrides other;
  other.setFromStored(Field::BionicReading, 1, BookReaderOverrides::current());
  ASSERT_TRUE(BookReaderOverridesFile::save(dir_, other));
  BookReaderOverrides read;
  ASSERT_EQ(BookReaderOverridesFile::load(dir_, read), Loaded::Yes);
  EXPECT_EQ(read, other);
  EXPECT_FALSE(fs::exists(path(".old")));
}

TEST_F(BookReaderOverridesFileTest, ABookWithNoFileHasNoSettings) {
  BookReaderOverrides read = someSettings();
  EXPECT_EQ(BookReaderOverridesFile::load(dir_, read), Loaded::None);
  EXPECT_EQ(read, someSettings()) << "a failed load leaves what it was given";
}

TEST_F(BookReaderOverridesFileTest, SettingsBackToTheGlobalOnesRemoveTheFile) {
  ASSERT_TRUE(BookReaderOverridesFile::save(dir_, someSettings()));
  ASSERT_TRUE(BookReaderOverridesFile::save(dir_, BookReaderOverrides{}));
  EXPECT_FALSE(fs::exists(path()));
  // And with no file there, nothing to remove is no failure.
  EXPECT_TRUE(BookReaderOverridesFile::save(dir_, BookReaderOverrides{}));
}

TEST_F(BookReaderOverridesFileTest, ACutFileIsNotRead) {
  const std::string whole = fileWith(BookReaderOverrides::kFieldCount, 1, "Literata");
  for (const size_t length : {size_t{0}, size_t{3}, size_t{6}, whole.size() - 9, whole.size() - 1}) {
    writeBytes(whole.substr(0, length));
    BookReaderOverrides read;
    EXPECT_EQ(BookReaderOverridesFile::load(dir_, read), Loaded::None) << "length " << length;
  }
}

// The book may have settings: whoever takes this for "none" writes over them.
TEST_F(BookReaderOverridesFileTest, ACardThatDoesNotGiveTheFileIsNoBookWithoutSettings) {
  ASSERT_TRUE(BookReaderOverridesFile::save(dir_, someSettings()));
  BookReaderOverrides read;

  HalStorage::failLookups = -1;
  EXPECT_EQ(BookReaderOverridesFile::load(dir_, read), Loaded::Failed);
  HalStorage::failLookups = 0;

  HalStorage::failReadOpens = true;
  EXPECT_EQ(BookReaderOverridesFile::load(dir_, read), Loaded::Failed);
  HalStorage::failReadOpens = false;

  EXPECT_EQ(read, BookReaderOverrides{});
  EXPECT_EQ(BookReaderOverridesFile::load(dir_, read), Loaded::Yes);
  EXPECT_EQ(read, someSettings());
}

TEST_F(BookReaderOverridesFileTest, AFileOfAnotherKindIsNotRead) {
  std::string bytes = fileWith(BookReaderOverrides::kFieldCount, 1);
  bytes[0] = 'X';
  writeBytes(bytes);
  BookReaderOverrides read;
  EXPECT_EQ(BookReaderOverridesFile::load(dir_, read), Loaded::None);

  bytes = fileWith(BookReaderOverrides::kFieldCount, 1);
  bytes[2] = 0;  // no version there ever was
  writeBytes(bytes);
  EXPECT_EQ(BookReaderOverridesFile::load(dir_, read), Loaded::None);
  EXPECT_TRUE(BookReaderOverridesFile::save(dir_, someSettings())) << "and may be written over";
}

// After going back to an older firmware: the file is not read, and not lost.
TEST_F(BookReaderOverridesFileTest, AFileInTheFormatOfANewerFirmwareIsLeftAsItIs) {
  std::string bytes = fileWith(BookReaderOverrides::kFieldCount, 1);
  bytes[2] = 2;
  writeBytes(bytes);
  BookReaderOverrides read;
  EXPECT_EQ(BookReaderOverridesFile::load(dir_, read), Loaded::Failed);
  EXPECT_EQ(read, BookReaderOverrides{});
  EXPECT_FALSE(BookReaderOverridesFile::save(dir_, someSettings()));
  EXPECT_FALSE(BookReaderOverridesFile::save(dir_, BookReaderOverrides{})) << "nor removed";
  std::ifstream file(path(), std::ios::binary);
  EXPECT_EQ(std::string(std::istreambuf_iterator<char>(file), {}), bytes);
}

TEST_F(BookReaderOverridesFileTest, AFileFromAnOlderFirmwareLeavesTheLaterFieldsFollowingTheSettings) {
  writeBytes(fileWith(3, 1));
  BookReaderOverrides read;
  ASSERT_EQ(BookReaderOverridesFile::load(dir_, read), Loaded::Yes);
  EXPECT_EQ(read.get(Field::EmbeddedStyle), 1);
  EXPECT_EQ(read.get(Field::ImageRendering), 1);
  EXPECT_EQ(read.get(Field::FontFamily), 1);
  for (uint8_t i = 3; i < BookReaderOverrides::kFieldCount; ++i) {
    EXPECT_EQ(read.get(static_cast<Field>(i)), -1) << "field " << int{i};
  }
}

TEST_F(BookReaderOverridesFileTest, AFileFromANewerFirmwareReadsTheFieldsThisOneKnows) {
  writeBytes(fileWith(BookReaderOverrides::kFieldCount + 3, 0, "Literata"));
  BookReaderOverrides read;
  ASSERT_EQ(BookReaderOverridesFile::load(dir_, read), Loaded::Yes);
  EXPECT_EQ(read.get(Field::Hyphenation), 0);
  EXPECT_EQ(read.get(Field::PublisherFonts), 0);
  EXPECT_EQ(read.sdFontFamilyOverride, "Literata");
}

TEST_F(BookReaderOverridesFileTest, SizesAreReadInTheNumberingTheFileWasWrittenIn) {
  // Font size 1 in a file stamped before point sizes is a FONT_SIZE rung, converted as recent.json converts it.
  writeBytes(fileWith(BookReaderOverrides::kFieldCount, 1, "", 0));
  BookReaderOverrides read;
  ASSERT_EQ(BookReaderOverridesFile::load(dir_, read), Loaded::Yes);
  EXPECT_EQ(read.get(Field::FontSize), static_cast<int8_t>(CrossPointSettings::fontPointSizeFromStored(1, 0)));
}

TEST_F(BookReaderOverridesFileTest, TheSetAsideCopyIsReadWhenAReplaceWasCutShort) {
  ASSERT_TRUE(BookReaderOverridesFile::save(dir_, someSettings()));
  // FileReplace moved the old file aside and stopped before the new one moved in.
  fs::rename(path(), path(".old"));
  BookReaderOverrides read;
  ASSERT_EQ(BookReaderOverridesFile::load(dir_, read), Loaded::Yes);
  EXPECT_EQ(read, someSettings());
}

// The save after a cut went through, and left the set-aside copy: every save after that was refused over it.
TEST_F(BookReaderOverridesFileTest, SavingGoesOnAfterAReplaceWasCutShort) {
  ASSERT_TRUE(BookReaderOverridesFile::save(dir_, someSettings()));
  fs::rename(path(), path(".old"));
  BookReaderOverrides changed = someSettings();
  for (const int8_t hyphenation : {1, 0, 1}) {
    changed.setFromStored(Field::Hyphenation, hyphenation, BookReaderOverrides::current());
    ASSERT_TRUE(BookReaderOverridesFile::save(dir_, changed));
    BookReaderOverrides read;
    ASSERT_EQ(BookReaderOverridesFile::load(dir_, read), Loaded::Yes);
    EXPECT_EQ(read, changed);
  }
  EXPECT_FALSE(fs::exists(path(".old")));
}

// Settings the reader dropped after a cut came back from the set-aside copy.
TEST_F(BookReaderOverridesFileTest, DroppedSettingsDoNotComeBackFromTheSetAsideCopy) {
  ASSERT_TRUE(BookReaderOverridesFile::save(dir_, someSettings()));
  fs::rename(path(), path(".old"));
  ASSERT_TRUE(BookReaderOverridesFile::save(dir_, BookReaderOverrides{}));
  BookReaderOverrides read;
  EXPECT_EQ(BookReaderOverridesFile::load(dir_, read), Loaded::None);
}

// The expected bytes are worked out from the layout docs/file-formats.md gives, as written before there were profiles:
// only the count (17 then) and the value before the name's length are new.
TEST_F(BookReaderOverridesFileTest, TheFileKeepsItsBytes) {
  BookReaderOverrides overrides;
  overrides.embeddedStyleOverride = 1;
  overrides.imageRenderingOverride = 1;
  overrides.sdFontFamilyOverride = "Literata";
  overrides.fontSizeOverride = 12;
  overrides.bionicReadingOverride = 1;
  overrides.paragraphAlignmentOverride = 2;
  overrides.textAntiAliasingOverride = 1;
  overrides.hyphenationOverride = 0;
  overrides.fontSizeNormalizationOverride = 1;
  overrides.guideDotsOverride = 0;
  overrides.inlineFootnotePreviewsOverride = 1;
  overrides.lineSpacingOverride = 6;
  overrides.verticalTextOverride = 1;
  overrides.publisherFontsOverride = 1;
  overrides.marginHorizontalOverride = 20;
  overrides.extraParagraphSpacingOverride = 0;
  overrides.textDarknessOverride = 1;
  overrides.profileOverride = 5;
  overrides.fontWeightOverride = 2;
  overrides.wordSpacingOverride = 6;
  overrides.characterSpacingOverride = 4;
  ASSERT_TRUE(BookReaderOverridesFile::save(dir_, overrides));

  const unsigned char expected[] = {'B', 'O', 1,    2,   2,   21,  // header
                                    1,   1,   0xFF, 12,  1,   2,   1,   0,   1,
                                    0,   1,   6,    1,   1,   20,  0,   1,  // master's 17
                                    5,                                      // the profile
                                    2,                                      // the font weight
                                    6,   4,                                 // the word and character spacing
                                    8,   'L', 'i',  't', 'e', 'r', 'a', 't', 'a'};
  EXPECT_EQ(readBytes(), std::string(std::begin(expected), std::end(expected)));
}

TEST_F(BookReaderOverridesFileTest, AFileFromBeforeProfilesHasNonePicked) {
  writeBytes(fileWith(17, 1, "Literata"));
  BookReaderOverrides read;
  ASSERT_EQ(BookReaderOverridesFile::load(dir_, read), Loaded::Yes);
  EXPECT_EQ(read.profileOverride, -1);
  EXPECT_EQ(read.textDarknessOverride, 1);
  EXPECT_EQ(read.sdFontFamilyOverride, "Literata");
}

TEST_F(BookReaderOverridesFileTest, AFileFromBeforeFontWeightsFollowsTheSetting) {
  writeBytes(fileWith(18, 1, "Literata"));
  BookReaderOverrides read;
  ASSERT_EQ(BookReaderOverridesFile::load(dir_, read), Loaded::Yes);
  EXPECT_EQ(read.fontWeightOverride, -1);
  EXPECT_EQ(read.profileOverride, 1);
  EXPECT_EQ(read.sdFontFamilyOverride, "Literata");
}

TEST_F(BookReaderOverridesFileTest, AFileFromBeforeTheTextSpacingsFollowsTheSettings) {
  writeBytes(fileWith(19, 1, "Literata"));
  BookReaderOverrides read;
  ASSERT_EQ(BookReaderOverridesFile::load(dir_, read), Loaded::Yes);
  EXPECT_EQ(read.wordSpacingOverride, -1);
  EXPECT_EQ(read.characterSpacingOverride, -1);
  EXPECT_EQ(read.fontWeightOverride, 1);
  EXPECT_EQ(read.sdFontFamilyOverride, "Literata");
}

TEST_F(BookReaderOverridesFileTest, AProfileIdOutOfRangeLoadsAsNonePicked) {
  struct Case {
    int8_t stored;
    int8_t loaded;
  };
  for (const Case c : {Case{0, 0}, Case{1, 1}, Case{126, 126}, Case{127, -1}, Case{-2, -1}}) {
    std::string bytes = fileWith(BookReaderOverrides::kFieldCount, -1);
    bytes[6 + static_cast<size_t>(Field::Profile)] = static_cast<char>(c.stored);
    writeBytes(bytes);
    BookReaderOverrides read;
    ASSERT_EQ(BookReaderOverridesFile::load(dir_, read), Loaded::Yes);
    EXPECT_EQ(read.profileOverride, c.loaded) << "stored " << int{c.stored};
  }
}

// "None" picked is a choice of the book's own: without the file the default profile would apply again.
TEST_F(BookReaderOverridesFileTest, PickingNoProfileIsWritten) {
  BookReaderOverrides none;
  none.profileOverride = 0;
  ASSERT_TRUE(BookReaderOverridesFile::save(dir_, none));
  BookReaderOverrides read;
  ASSERT_EQ(BookReaderOverridesFile::load(dir_, read), Loaded::Yes);
  EXPECT_EQ(read, none);
}
