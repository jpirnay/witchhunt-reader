// ReadingProfiles: the reading profiles in profiles.bin. Runs over a real folder through the stdio storage shim.
#include <HalStorage.h>
#include <esp_heap_caps.h>
#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "CrossPointSettings.h"
#include "Epub/LineSpacing.h"
#include "ReadingProfiles.h"

namespace fs = std::filesystem;
using Change = ReadingProfiles::Change;
using FileType = ReadingProfile::DefaultFor::FileType;
using Field = BookReaderOverrides::Field;

namespace {

const char* const kFile = "card/profiles.bin";

void writeBytes(const std::string& bytes, const std::string& path = kFile) {
  std::ofstream(path, std::ios::binary) << bytes;
}

std::string readBytes(const std::string& path = kFile) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

BookReaderOverrides someValues() {
  BookReaderOverrides values;
  const auto numbering = BookReaderOverrides::current();
  values.setFromStored(Field::Hyphenation, 0, numbering);
  values.setFromStored(Field::LineSpacing, static_cast<int>(LineSpacingStep::Pct120), numbering);
  values.setSdFontFamilyFromStored("Literata");
  return values;
}

struct Record {
  uint8_t id = 1;
  uint8_t fileType = 0;
  uint8_t rightToLeft = 0;
  std::string language = {};
  std::string name = "A";
  std::string extra = {};
};

// A record as docs/file-formats.md lays it out, with every setting value -1 and no family name.
std::string record(const Record& r) {
  std::string body = {static_cast<char>(r.id), static_cast<char>(r.fileType), static_cast<char>(r.rightToLeft)};
  body.push_back(static_cast<char>(r.language.size()));
  body += r.language;
  body.push_back(static_cast<char>(r.name.size()));
  body += r.name;
  body.push_back(static_cast<char>(CrossPointSettings::FONT_SIZE_ORDER_VERSION));
  body.push_back(static_cast<char>(LINE_SPACING_ORDER_VERSION));
  body.push_back(static_cast<char>(BookReaderOverrides::kFieldCount));
  body.append(BookReaderOverrides::kFieldCount, static_cast<char>(-1));
  body.push_back(0);
  body += r.extra;
  return std::string{static_cast<char>(body.size() & 0xFF), static_cast<char>(body.size() >> 8)} + body;
}

std::string header(const uint8_t count, const uint8_t nextId = 10, const uint8_t version = 1) {
  return std::string{'R', 'P', static_cast<char>(version), static_cast<char>(nextId), static_cast<char>(count)};
}

uint8_t addNamed(ReadingProfiles& profiles, const std::string& name) {
  uint8_t id = 0;
  EXPECT_EQ(profiles.add(name, someValues(), id), Change::Ok) << name;
  return id;
}

class ReadingProfilesTest : public ::testing::Test {
 protected:
  void SetUp() override {
    previous_ = fs::current_path();
    const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
    work_ = fs::path(READING_PROFILES_TEST_ROOT) / info->name();
    fs::remove_all(work_);
    fs::create_directories(work_ / "card");
    fs::current_path(work_);
  }
  void TearDown() override {
    HalFile::failReadsFrom = -1;
    HalFile::failWritesFrom = -1;
    HalStorage::failReadOpens = false;
    HalStorage::failLookups = 0;
    fs::current_path(previous_);
    fs::remove_all(work_);
  }

  // What must hold of a file this firmware could not read: nothing listed, no change, not a byte touched. The faults a
  // test injected are lifted first, so it is the loaded object that refuses and not the card.
  static void expectLeftAlone(ReadingProfiles& profiles, const std::string& bytes) {
    HalFile::failReadsFrom = -1;
    HalStorage::failReadOpens = false;
    EXPECT_TRUE(profiles.all().empty());
    EXPECT_TRUE(profiles.unreadable()) << "else it looks like no profiles";
    uint8_t id = 77;
    EXPECT_EQ(profiles.add("New", someValues(), id), Change::CardError);
    EXPECT_EQ(id, 77);
    ReadingProfile profile;
    profile.id = 1;
    EXPECT_EQ(profiles.update(profile), Change::CardError);
    EXPECT_EQ(profiles.remove(1), Change::CardError);
    EXPECT_TRUE(profiles.all().empty());
    EXPECT_EQ(readBytes(), bytes);
    EXPECT_FALSE(fs::exists("card/profiles.bin.tmp"));
    EXPECT_FALSE(fs::exists("card/profiles.bin.old"));
  }

  // What must hold of a damaged file: nothing listed, and the next change replaces it.
  static void expectReplaced(const std::string& bytes) {
    writeBytes(bytes);
    ReadingProfiles profiles = ReadingProfiles::load();
    EXPECT_TRUE(profiles.all().empty());
    addNamed(profiles, "New");
    const ReadingProfiles read = ReadingProfiles::load();
    ASSERT_EQ(read.all().size(), 1u);
    EXPECT_EQ(read.all()[0].name, "New");
  }

 private:
  fs::path previous_;
  fs::path work_;
};

}  // namespace

TEST_F(ReadingProfilesTest, WithNoFileThereAreNoneAndTheFirstChangeMakesIt) {
  fs::remove_all("card");
  ReadingProfiles profiles = ReadingProfiles::load();
  EXPECT_TRUE(profiles.all().empty());
  EXPECT_FALSE(profiles.unreadable());
  EXPECT_FALSE(fs::exists(kFile));
  EXPECT_EQ(addNamed(profiles, "First"), 1);
  EXPECT_TRUE(fs::exists(kFile));
}

TEST_F(ReadingProfilesTest, EightProfilesComeBackEqualAndTheNinthIsRefused) {
  ReadingProfiles profiles = ReadingProfiles::load();
  for (int i = 0; i < 8; ++i) addNamed(profiles, "Profile " + std::to_string(i));
  ASSERT_EQ(profiles.all().size(), 8u);
  ReadingProfile changed = *profiles.find(3);
  changed.defaultFor = {FileType::Markdown, "he", true};
  changed.values.marginHorizontalOverride = 20;
  ASSERT_EQ(profiles.update(changed), Change::Ok);

  const ReadingProfiles read = ReadingProfiles::load();
  ASSERT_EQ(read.all().size(), 8u);
  for (size_t i = 0; i < 8; ++i) {
    const ReadingProfile& a = profiles.all()[i];
    const ReadingProfile& b = read.all()[i];
    EXPECT_EQ(b.id, i + 1);
    EXPECT_EQ(b.name, "Profile " + std::to_string(i));
    EXPECT_EQ(b.defaultFor, a.defaultFor);
    EXPECT_EQ(b.values, a.values);
  }
  EXPECT_EQ(read.find(3)->defaultFor, changed.defaultFor);
  EXPECT_EQ(read.find(3)->values, changed.values);

  const std::string before = readBytes();
  uint8_t id = 77;
  EXPECT_EQ(profiles.add("Ninth", someValues(), id), Change::Full);
  EXPECT_EQ(id, 77);
  EXPECT_EQ(profiles.all().size(), 8u);
  EXPECT_EQ(readBytes(), before);
}

// The layout docs/file-formats.md gives, byte for byte.
TEST_F(ReadingProfilesTest, TheFileHasTheDocumentedLayout) {
  ReadingProfiles profiles = ReadingProfiles::load();
  uint8_t id = 0;
  ASSERT_EQ(profiles.add("Zh", BookReaderOverrides{}, id), Change::Ok);
  ReadingProfile profile = *profiles.find(id);
  profile.defaultFor = {FileType::Txt, "zh", false};
  ASSERT_EQ(profiles.update(profile), Change::Ok);
  Record expected;
  expected.fileType = 2;
  expected.language = "zh";
  expected.name = "Zh";
  EXPECT_EQ(readBytes(), header(1, 2) + record(expected));
}

TEST_F(ReadingProfilesTest, ALongNameIsCutAtAWholeCharacter) {
  // 31 bytes, then a two-byte character across the limit, 40 bytes in all.
  const std::string whole(31, 'a');
  const std::string name = whole + "\xC3\xA9" + std::string(7, 'b');
  ReadingProfiles profiles = ReadingProfiles::load();
  const uint8_t id = addNamed(profiles, name);
  ASSERT_NE(profiles.find(id), nullptr);
  EXPECT_EQ(profiles.find(id)->name, whole);
  EXPECT_EQ(ReadingProfiles::load().find(id)->name, whole);

  ReadingProfile profile = *profiles.find(id);
  profile.name = std::string(30, 'c') + "\xC3\xA9" + std::string(8, 'd');  // the character ends at the limit
  ASSERT_EQ(profiles.update(profile), Change::Ok);
  EXPECT_EQ(profiles.find(id)->name, std::string(30, 'c') + "\xC3\xA9");
  EXPECT_EQ(ReadingProfiles::load().find(id)->name, std::string(30, 'c') + "\xC3\xA9");
}

TEST_F(ReadingProfilesTest, RightToLeftNeedsALanguageAndAProfilePicksNoProfile) {
  ReadingProfiles profiles = ReadingProfiles::load();
  uint8_t id = 0;
  BookReaderOverrides values = someValues();
  values.profileOverride = 4;
  ASSERT_EQ(profiles.add("A", values, id), Change::Ok);
  EXPECT_EQ(profiles.find(id)->values.profileOverride, -1);
  ReadingProfile profile = *profiles.find(id);
  profile.defaultFor = {FileType::Epub, "", true};
  profile.values.profileOverride = 0;
  ASSERT_EQ(profiles.update(profile), Change::Ok);
  const ReadingProfiles read = ReadingProfiles::load();
  for (const ReadingProfiles* checked : {static_cast<const ReadingProfiles*>(&profiles), &read}) {
    ASSERT_NE(checked->find(id), nullptr);
    EXPECT_FALSE(checked->find(id)->defaultFor.rightToLeft);
    EXPECT_EQ(checked->find(id)->values.profileOverride, -1);
  }
}

TEST_F(ReadingProfilesTest, AProfileIsADefaultByTypeOrLanguage) {
  EXPECT_FALSE((ReadingProfile::DefaultFor{}).any());
  EXPECT_TRUE((ReadingProfile::DefaultFor{FileType::Epub, "", false}).any());
  EXPECT_TRUE((ReadingProfile::DefaultFor{FileType::Any, "zh", false}).any());
}

TEST_F(ReadingProfilesTest, AnUnknownIdIsNotFoundAndNothingIsWritten) {
  ReadingProfiles profiles = ReadingProfiles::load();
  addNamed(profiles, "A");
  const std::string before = readBytes();
  ReadingProfile profile;
  profile.id = 9;
  EXPECT_EQ(profiles.update(profile), Change::NotFound);
  EXPECT_EQ(profiles.remove(9), Change::NotFound);
  EXPECT_EQ(profiles.find(9), nullptr);
  EXPECT_EQ(readBytes(), before);
}

TEST_F(ReadingProfilesTest, ARemovedIdIsNotHandedOutAgainEvenWithNoProfileLeft) {
  ReadingProfiles profiles = ReadingProfiles::load();
  addNamed(profiles, "A");
  const uint8_t second = addNamed(profiles, "B");
  ASSERT_EQ(profiles.remove(second), Change::Ok);
  EXPECT_EQ(addNamed(profiles, "C"), 3);
  ASSERT_EQ(profiles.remove(1), Change::Ok);
  ASSERT_EQ(profiles.remove(3), Change::Ok);
  EXPECT_EQ(readBytes(), header(0, 4));
  ReadingProfiles read = ReadingProfiles::load();
  EXPECT_TRUE(read.all().empty());
  EXPECT_EQ(addNamed(read, "D"), 4);
}

TEST_F(ReadingProfilesTest, AfterTheLastIdTheLowestFreeOneIsTaken) {
  writeBytes(header(2, 125) + record({.id = 1}) + record({.id = 3}));
  ReadingProfiles profiles = ReadingProfiles::load();
  EXPECT_EQ(addNamed(profiles, "A"), 125);
  EXPECT_EQ(addNamed(profiles, "B"), 126);
  EXPECT_EQ(addNamed(profiles, "C"), 2);
  ReadingProfiles read = ReadingProfiles::load();
  EXPECT_EQ(addNamed(read, "D"), 4);
}

TEST_F(ReadingProfilesTest, TheFullestFileIsUnderTwoKilobytes) {
  ReadingProfiles profiles = ReadingProfiles::load();
  BookReaderOverrides values = someValues();
  values.setSdFontFamilyFromStored(std::string(63, 'f'));
  for (int i = 0; i < 8; ++i) {
    uint8_t id = 0;
    ASSERT_EQ(profiles.add(std::string(ReadingProfiles::kMaxNameBytes, 'n'), values, id), Change::Ok);
    ReadingProfile profile = *profiles.find(id);
    profile.defaultFor = {FileType::Markdown, std::string(20, 'l'), true};
    ASSERT_EQ(profiles.update(profile), Change::Ok);
  }
  EXPECT_LT(fs::file_size(kFile), 2048u);
  RecordProperty("fullest_file_bytes", static_cast<int>(fs::file_size(kFile)));
  RecordProperty("profile_bytes_on_host", static_cast<int>(sizeof(ReadingProfile)));
  const ReadingProfiles read = ReadingProfiles::load();
  ASSERT_EQ(read.all().size(), 8u);
  EXPECT_EQ(read.all()[7].values.sdFontFamilyOverride, std::string(63, 'f'));
  EXPECT_EQ(read.all()[7].defaultFor.language, std::string(ReadingProfiles::kMaxLanguageBytes, 'l'));
}

TEST_F(ReadingProfilesTest, AFailedWriteLeavesTheObjectAndTheFileAsTheyWere) {
  ReadingProfiles profiles = ReadingProfiles::load();
  addNamed(profiles, "A");
  ASSERT_EQ(profiles.all().size(), 1u);
  const std::string before = readBytes();
  HalFile::failWritesFrom = 4;
  uint8_t id = 77;
  EXPECT_EQ(profiles.add("B", someValues(), id), Change::CardError);
  EXPECT_EQ(id, 77);
  ReadingProfile profile = *profiles.find(1);
  profile.name = "Changed";
  EXPECT_EQ(profiles.update(profile), Change::CardError);
  EXPECT_EQ(profiles.remove(1), Change::CardError);
  HalFile::failWritesFrom = -1;
  ASSERT_EQ(profiles.all().size(), 1u);
  EXPECT_EQ(profiles.all()[0].name, "A");
  EXPECT_EQ(readBytes(), before);
  EXPECT_FALSE(fs::exists("card/profiles.bin.tmp"));
  EXPECT_EQ(addNamed(profiles, "B"), 2) << "a failed add hands out no id";
}

TEST_F(ReadingProfilesTest, WithoutHeapNothingChanges) {
  ReadingProfiles profiles = ReadingProfiles::load();
  addNamed(profiles, "A");
  const std::string before = readBytes();
  {
    HostLargestFreeBlock fragmented(64);
    uint8_t id = 0;
    EXPECT_EQ(profiles.add("B", someValues(), id), Change::CardError);
    EXPECT_EQ(profiles.remove(1), Change::CardError);
  }
  EXPECT_EQ(profiles.all().size(), 1u);
  EXPECT_EQ(readBytes(), before);
}

TEST_F(ReadingProfilesTest, AFileTheLookupMissedIsNotWrittenOver) {
  const std::string bytes = header(1) + record({});
  writeBytes(bytes);
  HalStorage::failLookups = -1;
  ReadingProfiles profiles = ReadingProfiles::load();
  HalStorage::failLookups = 0;
  EXPECT_TRUE(profiles.all().empty());
  EXPECT_TRUE(profiles.unreadable()) << "else it looks like no profiles";
  uint8_t id = 77;
  EXPECT_EQ(profiles.add("New", someValues(), id), Change::CardError);
  EXPECT_EQ(id, 77);
  EXPECT_TRUE(profiles.all().empty());
  EXPECT_EQ(readBytes(), bytes);
  EXPECT_FALSE(fs::exists("card/profiles.bin.tmp"));
  EXPECT_FALSE(fs::exists("card/profiles.bin.old"));
}

TEST_F(ReadingProfilesTest, AStaleSetAsideCopyIsNotTakenForAMissedFile) {
  const std::string older = header(1) + record({.id = 1, .name = "older"});
  const std::string newer = header(2) + record({.id = 1, .name = "older"}) + record({.id = 2, .name = "newer"});
  writeBytes(older, "card/profiles.bin.old");
  writeBytes(newer);
  HalStorage::failLookups = 1;
  ReadingProfiles profiles = ReadingProfiles::load();
  EXPECT_TRUE(profiles.all().empty());
  EXPECT_TRUE(profiles.unreadable());
  uint8_t id = 0;
  EXPECT_EQ(profiles.add("New", someValues(), id), Change::CardError);
  EXPECT_EQ(profiles.remove(1), Change::CardError);
  EXPECT_EQ(readBytes(), newer);
  EXPECT_EQ(readBytes("card/profiles.bin.old"), older);
  EXPECT_FALSE(fs::exists("card/profiles.bin.tmp"));
}

TEST_F(ReadingProfilesTest, WithNoFileTheSameObjectCanChangeTwice) {
  ReadingProfiles profiles = ReadingProfiles::load();
  addNamed(profiles, "A");
  addNamed(profiles, "B");
  EXPECT_EQ(ReadingProfiles::load().all().size(), 2u);
}

TEST_F(ReadingProfilesTest, TheSetAsideCopyIsReadWhenAReplaceWasCutShort) {
  ReadingProfiles profiles = ReadingProfiles::load();
  addNamed(profiles, "A");
  ASSERT_TRUE(fs::exists(kFile));
  fs::rename(kFile, "card/profiles.bin.old");
  ReadingProfiles read = ReadingProfiles::load();
  ASSERT_EQ(read.all().size(), 1u);
  EXPECT_EQ(read.all()[0].name, "A");
  addNamed(read, "B");
  EXPECT_EQ(ReadingProfiles::load().all().size(), 2u);
  EXPECT_FALSE(fs::exists("card/profiles.bin.old"));
}

TEST_F(ReadingProfilesTest, ARecordWithBytesALaterFirmwareAppendedIsRead) {
  writeBytes(header(2) + record({.id = 1, .name = "A", .extra = "later"}) + record({.id = 2, .name = "B"}));
  const ReadingProfiles read = ReadingProfiles::load();
  ASSERT_EQ(read.all().size(), 2u);
  EXPECT_EQ(read.all()[0].name, "A");
  EXPECT_EQ(read.all()[1].name, "B");
}

TEST_F(ReadingProfilesTest, ACutLastRecordKeepsTheWholeOnesBeforeIt) {
  const std::string bytes = header(2) + record({.id = 1, .name = "A"}) + record({.id = 2, .name = "B"});
  const size_t second = record({.id = 2, .name = "B"}).size();
  for (const size_t cut : {size_t{1}, second - 1}) {
    writeBytes(bytes.substr(0, bytes.size() - cut));
    ReadingProfiles read = ReadingProfiles::load();
    ASSERT_EQ(read.all().size(), 1u) << "cut " << cut;
    EXPECT_EQ(read.all()[0].name, "A");
    addNamed(read, "C");
    const ReadingProfiles again = ReadingProfiles::load();
    ASSERT_EQ(again.all().size(), 2u);
    EXPECT_EQ(again.all()[1].name, "C");
  }
}

TEST_F(ReadingProfilesTest, ADamagedFileGivesNoneAndIsReplaced) {
  expectReplaced("XP" + header(1).substr(2) + record({}));
  expectReplaced("");
  expectReplaced("RP");
  expectReplaced(header(1).substr(0, 4));
}

TEST_F(ReadingProfilesTest, ARecordThatCannotBeReadIsSkipped) {
  std::string cutSettings = record({.id = 4});
  cutSettings.pop_back();
  cutSettings[0] = static_cast<char>(cutSettings[0] - 1);
  writeBytes(header(6) + record({.id = 0, .name = "zero"}) + record({.id = 127, .name = "high"}) +
             record({.id = 3, .name = "kept"}) + record({.id = 3, .name = "twice"}) + cutSettings +
             record({.id = 5, .name = "last"}));
  const ReadingProfiles read = ReadingProfiles::load();
  ASSERT_EQ(read.all().size(), 2u);
  EXPECT_EQ(read.all()[0].name, "kept");
  EXPECT_EQ(read.all()[1].name, "last");
}

TEST_F(ReadingProfilesTest, AFileTypeOfALaterFirmwareIsNoDefault) {
  writeBytes(header(2) + record({.id = 1, .fileType = 4, .rightToLeft = 1, .language = "he"}) +
             record({.id = 2, .rightToLeft = 1}));
  const ReadingProfiles read = ReadingProfiles::load();
  ASSERT_EQ(read.all().size(), 2u);
  EXPECT_EQ(read.all()[0].defaultFor, ReadingProfile::DefaultFor{});
  EXPECT_FALSE(read.all()[1].defaultFor.rightToLeft);
}

TEST_F(ReadingProfilesTest, AnotherVersionIsLeftAlone) {
  const std::string bytes = header(1, 10, 2) + record({});
  writeBytes(bytes);
  ReadingProfiles profiles = ReadingProfiles::load();
  expectLeftAlone(profiles, bytes);
}

TEST_F(ReadingProfilesTest, AFileThatCannotBeOpenedIsLeftAlone) {
  const std::string bytes = header(1) + record({});
  writeBytes(bytes);
  HalStorage::failReadOpens = true;
  ReadingProfiles profiles = ReadingProfiles::load();
  expectLeftAlone(profiles, bytes);
}

TEST_F(ReadingProfilesTest, AFileThatCannotBeReadIsLeftAlone) {
  const std::string bytes = header(1) + record({});
  writeBytes(bytes);
  HalFile::failReadsFrom = 0;
  ReadingProfiles profiles = ReadingProfiles::load();
  expectLeftAlone(profiles, bytes);
}

TEST_F(ReadingProfilesTest, ATooLargeFileIsLeftAlone) {
  const std::string bytes = header(1) + record({.extra = std::string(5000, 'x')});
  writeBytes(bytes);
  ReadingProfiles profiles = ReadingProfiles::load();
  expectLeftAlone(profiles, bytes);
}

TEST_F(ReadingProfilesTest, MoreProfilesThanThisFirmwareHoldsAreLeftAlone) {
  std::string bytes = header(9);
  for (uint8_t id = 1; id <= 9; ++id) bytes += record({.id = id});
  writeBytes(bytes);
  ReadingProfiles profiles = ReadingProfiles::load();
  expectLeftAlone(profiles, bytes);
}

TEST_F(ReadingProfilesTest, AFileThereIsNoMemoryToReadIsLeftAlone) {
  const std::string bytes = header(1) + record({});
  writeBytes(bytes);
  ReadingProfiles noBlock = [] {
    HostLargestFreeBlock fragmented(64);
    return ReadingProfiles::load();
  }();
  expectLeftAlone(noBlock, bytes);
  ReadingProfiles noHeap = [] {
    HostFreeHeap exhausted(64);
    return ReadingProfiles::load();
  }();
  expectLeftAlone(noHeap, bytes);
}

namespace {
void makeDefault(ReadingProfiles& profiles, const uint8_t id, const ReadingProfile::DefaultFor& condition) {
  ReadingProfile changed = *profiles.find(id);
  changed.defaultFor = condition;
  ASSERT_EQ(profiles.update(changed), Change::Ok);
}

// The id of the default for `format`, 0 without one.
int defaultIdOf(const ReadingProfiles& profiles, const BookFormat format) {
  const ReadingProfile* profile = profiles.defaultFor(BookTraits{format});
  return profile != nullptr ? profile->id : 0;
}

// The name of the default for a book with `traits`, "" without one.
std::string defaultNameOf(const ReadingProfiles& profiles, const BookTraits& traits) {
  const ReadingProfile* profile = profiles.defaultFor(traits);
  return profile != nullptr ? profile->name : "";
}
}  // namespace

TEST_F(ReadingProfilesTest, AFileTypeHasItsOwnDefaultAndOneWithALanguageIsNotIt) {
  ReadingProfiles profiles = ReadingProfiles::load();
  const uint8_t markdown = addNamed(profiles, "Notes");
  const uint8_t txt = addNamed(profiles, "Plain");
  const uint8_t chinese = addNamed(profiles, "Chinese");
  EXPECT_EQ(defaultIdOf(profiles, BookFormat::Markdown), 0) << "a new profile is no default";
  makeDefault(profiles, chinese, {FileType::Epub, "zh", false});
  makeDefault(profiles, markdown, {FileType::Markdown, "", false});
  makeDefault(profiles, txt, {FileType::Txt, "", false});
  EXPECT_EQ(defaultIdOf(profiles, BookFormat::Markdown), markdown);
  EXPECT_EQ(defaultIdOf(profiles, BookFormat::Txt), txt);
  EXPECT_EQ(defaultIdOf(profiles, BookFormat::Epub), 0);
  makeDefault(profiles, chinese, {FileType::Epub, "", false});
  EXPECT_EQ(defaultIdOf(profiles, BookFormat::Epub), chinese);
}

// Every condition that fits a Chinese Markdown book running from right to left, the one that counts first in front.
const ReadingProfile::DefaultFor kFitting[] = {
    {FileType::Markdown, "zh", true}, {FileType::Markdown, "zh", false}, {FileType::Markdown, "", false},
    {FileType::Any, "zh", true},      {FileType::Any, "zh", false},
};

TEST_F(ReadingProfilesTest, OfTwoDefaultsThatFitTheOneThatSaysMoreOfTheBookCounts) {
  const BookTraits book{BookFormat::Markdown, "zh-Hans", true};
  for (size_t first = 0; first < std::size(kFitting); ++first) {
    for (size_t second = first + 1; second < std::size(kFitting); ++second) {
      for (const bool firstIsFirstInTheFile : {true, false}) {
        SCOPED_TRACE(std::to_string(first) + " " + std::to_string(second));
        fs::remove(kFile);
        ReadingProfiles profiles = ReadingProfiles::load();
        const uint8_t a = addNamed(profiles, "A");
        const uint8_t b = addNamed(profiles, "B");
        makeDefault(profiles, a, kFitting[firstIsFirstInTheFile ? first : second]);
        makeDefault(profiles, b, kFitting[firstIsFirstInTheFile ? second : first]);
        EXPECT_EQ(defaultNameOf(profiles, book), firstIsFirstInTheFile ? "A" : "B");
      }
    }
  }
}

TEST_F(ReadingProfilesTest, ADefaultTakesNoBookThatFailsAPartOfIt) {
  ReadingProfiles profiles = ReadingProfiles::load();
  const uint8_t id = addNamed(profiles, "A");
  for (const auto& condition : kFitting) {
    SCOPED_TRACE(std::to_string(static_cast<int>(condition.fileType)) + condition.language);
    makeDefault(profiles, id, condition);
    const bool anyType = condition.fileType == FileType::Any;
    const bool anyLanguage = condition.language.empty();
    EXPECT_EQ(defaultNameOf(profiles, {BookFormat::Markdown, "zh", true}), "A");
    EXPECT_EQ(defaultNameOf(profiles, {BookFormat::Epub, "zh", true}), anyType ? "A" : "");
    EXPECT_EQ(defaultNameOf(profiles, {BookFormat::Markdown, "ja", true}), anyLanguage ? "A" : "");
    EXPECT_EQ(defaultNameOf(profiles, {BookFormat::Markdown, "", true}), anyLanguage ? "A" : "");
    EXPECT_EQ(defaultNameOf(profiles, {BookFormat::Markdown, "zh", false}), condition.rightToLeft ? "" : "A");
  }
}

// One picture of the whole list, with every place taken.
TEST_F(ReadingProfilesTest, EveryProfileCanBeADefaultAndEachBookGetsItsOwn) {
  ReadingProfiles profiles = ReadingProfiles::load();
  const struct {
    const char* name;
    ReadingProfile::DefaultFor condition;
  } defaults[] = {
      {"zh", {FileType::Any, "zh", false}},
      {"zh rtl", {FileType::Any, "zh", true}},
      {"md", {FileType::Markdown, "", false}},
      {"md zh", {FileType::Markdown, "zh", false}},
      {"md zh rtl", {FileType::Markdown, "zh", true}},
      {"epub", {FileType::Epub, "", false}},
      {"ja", {FileType::Any, "ja", false}},
      {"txt de", {FileType::Txt, "de", false}},
  };
  static_assert(std::size(defaults) == ReadingProfiles::kMaxProfiles);
  for (const auto& entry : defaults) makeDefault(profiles, addNamed(profiles, entry.name), entry.condition);

  const auto check = [](const ReadingProfiles& read) {
    EXPECT_EQ(defaultNameOf(read, {BookFormat::Markdown, "zh-TW", true}), "md zh rtl");
    EXPECT_EQ(defaultNameOf(read, {BookFormat::Markdown, "zh-TW", false}), "md zh");
    EXPECT_EQ(defaultNameOf(read, {BookFormat::Markdown, "de", false}), "md");
    EXPECT_EQ(defaultNameOf(read, {BookFormat::Markdown, "", false}), "md");
    EXPECT_EQ(defaultNameOf(read, {BookFormat::Epub, "zh", true}), "epub") << "the file type comes before a language";
    EXPECT_EQ(defaultNameOf(read, {BookFormat::Txt, "zh", true}), "zh rtl");
    EXPECT_EQ(defaultNameOf(read, {BookFormat::Txt, "zh", false}), "zh");
    EXPECT_EQ(defaultNameOf(read, {BookFormat::Txt, "ja", true}), "ja") << "right to left matters only where asked for";
    EXPECT_EQ(defaultNameOf(read, {BookFormat::Txt, "de", false}), "txt de");
    EXPECT_EQ(defaultNameOf(read, {BookFormat::Txt, "en", false}), "");
    EXPECT_EQ(defaultNameOf(read, {BookFormat::Txt, "", false}), "");
  };
  check(profiles);
  check(ReadingProfiles::load());
}

TEST_F(ReadingProfilesTest, ALanguageTakesEveryTagOfItsBooksAndNoOther) {
  ReadingProfiles profiles = ReadingProfiles::load();
  makeDefault(profiles, addNamed(profiles, "Chinese"), {FileType::Any, "zh", false});
  makeDefault(profiles, addNamed(profiles, "German"), {FileType::Any, "de", false});
  const auto of = [&profiles](const std::string& tag) {
    return defaultNameOf(profiles, {BookFormat::Epub, tag, false});
  };
  for (const char* tag : {"zh", "zh-Hant-TW", "ZH_cn", "zho", "chi", "lzh", "cn"}) EXPECT_EQ(of(tag), "Chinese") << tag;
  for (const char* tag : {"de", "de-AT", "ger", "DEU"}) EXPECT_EQ(of(tag), "German") << tag;
  for (const std::string& tag : {std::string(), std::string("zha"), std::string("cnr"), std::string("und"),
                                 std::string("-zh"), std::string(200, 'z')}) {
    EXPECT_EQ(of(tag), "") << tag;
  }
}

// From a newer firmware: a language this one has no name for.
TEST_F(ReadingProfilesTest, ALanguageOutsideTheTableIsMatchedToo) {
  writeBytes(header(1) + record({.id = 1, .language = "yi", .name = "Yiddish"}));
  const ReadingProfiles profiles = ReadingProfiles::load();
  EXPECT_EQ(defaultNameOf(profiles, {BookFormat::Epub, "yi-Hebr", false}), "Yiddish");
  EXPECT_EQ(defaultNameOf(profiles, {BookFormat::Epub, "", false}), "");
}

TEST_F(ReadingProfilesTest, TakingADefaultOverLeavesOneOwner) {
  ReadingProfiles profiles = ReadingProfiles::load();
  const uint8_t first = addNamed(profiles, "A");
  const uint8_t second = addNamed(profiles, "B");
  const uint8_t both = addNamed(profiles, "C");
  makeDefault(profiles, first, {FileType::Markdown, "", false});
  makeDefault(profiles, both, {FileType::Markdown, "zh", false});
  makeDefault(profiles, second, {FileType::Markdown, "", false});

  const ReadingProfiles read = ReadingProfiles::load();
  EXPECT_EQ(read.find(first)->defaultFor, ReadingProfile::DefaultFor{});
  EXPECT_EQ(read.find(second)->defaultFor, (ReadingProfile::DefaultFor{FileType::Markdown, "", false}));
  EXPECT_EQ(read.find(both)->defaultFor, (ReadingProfile::DefaultFor{FileType::Markdown, "zh", false}))
      << "another condition";
  EXPECT_EQ(profiles.find(first)->defaultFor, ReadingProfile::DefaultFor{});
}

// What a profile's page relies on when it writes the two rows at once, not one after the other.
TEST_F(ReadingProfilesTest, ADefaultForBothTakesNoneFromTheOwnersOfEitherPart) {
  ReadingProfiles profiles = ReadingProfiles::load();
  const uint8_t type = addNamed(profiles, "A");
  const uint8_t language = addNamed(profiles, "B");
  const uint8_t both = addNamed(profiles, "C");
  makeDefault(profiles, type, {FileType::Markdown, "", false});
  makeDefault(profiles, language, {FileType::Any, "zh", false});
  for (const ReadingProfile::DefaultFor& condition :
       {ReadingProfile::DefaultFor{FileType::Markdown, "zh", false}, ReadingProfile::DefaultFor{}}) {
    makeDefault(profiles, both, condition);
    const ReadingProfiles read = ReadingProfiles::load();
    EXPECT_EQ(read.find(type)->defaultFor, (ReadingProfile::DefaultFor{FileType::Markdown, "", false}));
    EXPECT_EQ(read.find(language)->defaultFor, (ReadingProfile::DefaultFor{FileType::Any, "zh", false}));
    EXPECT_EQ(read.find(both)->defaultFor, condition);
  }
}

TEST_F(ReadingProfilesTest, AFailedTakeOverLeavesBothAsTheyWere) {
  ReadingProfiles profiles = ReadingProfiles::load();
  const uint8_t first = addNamed(profiles, "A");
  const uint8_t second = addNamed(profiles, "B");
  makeDefault(profiles, first, {FileType::Txt, "", false});
  ReadingProfile changed = *profiles.find(second);
  changed.defaultFor = {FileType::Txt, "", false};
  HalFile::failWritesFrom = 4;
  EXPECT_EQ(profiles.update(changed), Change::CardError);
  HalFile::failWritesFrom = -1;
  EXPECT_EQ(defaultIdOf(profiles, BookFormat::Txt), first);
  EXPECT_EQ(defaultIdOf(ReadingProfiles::load(), BookFormat::Txt), first);
}

TEST_F(ReadingProfilesTest, OnlyAPickedProfileNeedsTheFileOnceNoneIsKnownToBeADefault) {
  ReadingProfiles::forgetDefaults();
  EXPECT_TRUE(ReadingProfiles::neededFor(-1, BookFormat::Epub)) << "unknown after a start";
  EXPECT_TRUE(ReadingProfiles::neededFor(3, BookFormat::Epub));
  EXPECT_FALSE(ReadingProfiles::neededFor(0, BookFormat::Epub)) << "None takes no profile whatever the file says";

  ReadingProfiles profiles = ReadingProfiles::load();  // no file
  EXPECT_FALSE(ReadingProfiles::neededFor(-1, BookFormat::Epub));
  EXPECT_TRUE(ReadingProfiles::neededFor(3, BookFormat::Epub));

  const uint8_t first = addNamed(profiles, "A");
  const uint8_t second = addNamed(profiles, "B");
  EXPECT_FALSE(ReadingProfiles::neededFor(-1, BookFormat::Epub));
  makeDefault(profiles, first, {FileType::Epub, "", false});
  EXPECT_TRUE(ReadingProfiles::neededFor(-1, BookFormat::Epub));
  ReadingProfiles::forgetDefaults();
  ReadingProfiles::load();
  EXPECT_TRUE(ReadingProfiles::neededFor(-1, BookFormat::Epub)) << "read from the file";
  ASSERT_EQ(profiles.remove(second), Change::Ok);
  EXPECT_TRUE(ReadingProfiles::neededFor(-1, BookFormat::Epub));
  ASSERT_EQ(profiles.remove(first), Change::Ok);
  EXPECT_FALSE(ReadingProfiles::neededFor(-1, BookFormat::Epub));
}

TEST_F(ReadingProfilesTest, AFileThatWasNotReadSaysNothingAboutDefaults) {
  writeBytes(header(1, 10, 2) + record({}));  // a later version
  ReadingProfiles::forgetDefaults();
  ReadingProfiles::load();
  EXPECT_TRUE(ReadingProfiles::neededFor(-1, BookFormat::Epub));
}

TEST_F(ReadingProfilesTest, WhetherADefaultCouldApplyIsKnownPerFileType) {
  ReadingProfiles profiles = ReadingProfiles::load();
  const uint8_t id = addNamed(profiles, "A");
  const auto needed = [] {
    std::string formats;
    if (ReadingProfiles::neededFor(-1, BookFormat::Epub)) formats += 'e';
    if (ReadingProfiles::neededFor(-1, BookFormat::Txt)) formats += 't';
    if (ReadingProfiles::neededFor(-1, BookFormat::Markdown)) formats += 'm';
    return formats;
  };
  EXPECT_EQ(needed(), "");
  makeDefault(profiles, id, {FileType::Markdown, "", false});
  EXPECT_EQ(needed(), "m");
  EXPECT_TRUE(ReadingProfiles::neededFor(3, BookFormat::Epub)) << "an id always reads";
  EXPECT_FALSE(ReadingProfiles::neededFor(0, BookFormat::Markdown)) << "None never does";
  makeDefault(profiles, id, {FileType::Txt, "zh", false});
  EXPECT_EQ(needed(), "t");
  makeDefault(profiles, id, {FileType::Any, "zh", false});
  EXPECT_EQ(needed(), "etm") << "a language alone can apply to any file type";
  ReadingProfiles::forgetDefaults();
  EXPECT_EQ(needed(), "etm");
  ReadingProfiles::load();
  EXPECT_EQ(needed(), "etm");
}

TEST_F(ReadingProfilesTest, ALanguageCouldDecideWhereOneOfTheDefaultsForTheTypeNamesALanguage) {
  ReadingProfiles profiles = ReadingProfiles::load();
  const uint8_t plain = addNamed(profiles, "Plain");
  const uint8_t chinese = addNamed(profiles, "Chinese");
  const BookReaderOverrides nothingPicked;
  const auto decides = [&profiles, &nothingPicked] {
    std::string formats;
    if (profiles.languageCouldDecide(nothingPicked, BookFormat::Epub)) formats += 'e';
    if (profiles.languageCouldDecide(nothingPicked, BookFormat::Txt)) formats += 't';
    if (profiles.languageCouldDecide(nothingPicked, BookFormat::Markdown)) formats += 'm';
    return formats;
  };
  EXPECT_EQ(decides(), "") << "no default at all";
  makeDefault(profiles, plain, {FileType::Epub, "", false});
  EXPECT_EQ(decides(), "") << "the file type alone is known before the book is loaded";
  makeDefault(profiles, chinese, {FileType::Markdown, "zh", false});
  EXPECT_EQ(decides(), "m") << "a language for another file type only";
  makeDefault(profiles, chinese, {FileType::Epub, "zh", true});
  EXPECT_EQ(decides(), "e") << "beside a default for the type alone";
  makeDefault(profiles, chinese, {FileType::Any, "zh", false});
  EXPECT_EQ(decides(), "etm");
}

TEST_F(ReadingProfilesTest, ALanguageDecidesNothingForABookWithAProfileOrNonePicked) {
  ReadingProfiles profiles = ReadingProfiles::load();
  const uint8_t picked = addNamed(profiles, "Picked");
  makeDefault(profiles, addNamed(profiles, "Chinese"), {FileType::Any, "zh", false});
  BookReaderOverrides own;
  own.profileOverride = 0;
  EXPECT_FALSE(profiles.languageCouldDecide(own, BookFormat::Epub)) << "None";
  own.profileOverride = static_cast<int8_t>(picked);
  EXPECT_FALSE(profiles.languageCouldDecide(own, BookFormat::Epub));
  ASSERT_EQ(profiles.remove(picked), Change::Ok);
  EXPECT_TRUE(profiles.languageCouldDecide(own, BookFormat::Epub)) << "a profile that is gone counts as none picked";
}

TEST_F(ReadingProfilesTest, WhetherADefaultNamesALanguageIsKnownPerFileTypeWithoutTheFile) {
  ReadingProfiles profiles = ReadingProfiles::load();
  const uint8_t plain = addNamed(profiles, "Plain");
  const uint8_t chinese = addNamed(profiles, "Chinese");
  const auto named = [] {
    const size_t before = HalFile::opens;
    std::string formats;
    if (ReadingProfiles::hasLanguageDefaultFor(BookFormat::Epub)) formats += 'e';
    if (ReadingProfiles::hasLanguageDefaultFor(BookFormat::Txt)) formats += 't';
    if (ReadingProfiles::hasLanguageDefaultFor(BookFormat::Markdown)) formats += 'm';
    return formats + std::to_string(HalFile::opens - before);
  };
  EXPECT_EQ(named(), "0");
  makeDefault(profiles, plain, {FileType::Epub, "", false});
  EXPECT_EQ(named(), "0") << "a default for a file type alone names none";
  makeDefault(profiles, chinese, {FileType::Markdown, "zh", false});
  EXPECT_EQ(named(), "m0");
  makeDefault(profiles, chinese, {FileType::Any, "zh", true});
  EXPECT_EQ(named(), "etm0");

  ReadingProfiles::forgetDefaults();
  EXPECT_EQ(named(), "etm1") << "after a start the first question reads the file, once";
  ASSERT_EQ(profiles.remove(chinese), Change::Ok);
  ReadingProfiles::forgetDefaults();
  EXPECT_EQ(named(), "1");
  EXPECT_TRUE(ReadingProfiles::neededFor(-1, BookFormat::Epub)) << "the default for the type is still one";
}

TEST_F(ReadingProfilesTest, AFileThatWasNotReadMayNameALanguage) {
  writeBytes(header(1, 10, 2) + record({}));  // a later version
  ReadingProfiles::forgetDefaults();
  EXPECT_TRUE(ReadingProfiles::hasLanguageDefaultFor(BookFormat::Epub));
}

TEST_F(ReadingProfilesTest, ACardThatDoesNotAnswerSaysNothingAboutDefaults) {
  writeBytes(header(1) + record({.id = 1, .fileType = 1}));
  ReadingProfiles::forgetDefaults();
  HalStorage::failLookups = -1;
  ReadingProfiles::load();
  HalStorage::failLookups = 0;
  EXPECT_TRUE(ReadingProfiles::neededFor(-1, BookFormat::Epub));
}

// As when it is copied to the card over USB meanwhile.
TEST_F(ReadingProfilesTest, AFileThatTurnsUpAfterAllTakesBackWhatWasNoted) {
  ReadingProfiles::forgetDefaults();
  ReadingProfiles profiles = ReadingProfiles::load();
  EXPECT_FALSE(ReadingProfiles::neededFor(-1, BookFormat::Epub));
  writeBytes(header(1) + record({.id = 1, .fileType = 1}));
  uint8_t id = 0;
  EXPECT_EQ(profiles.add("New", someValues(), id), Change::CardError);
  EXPECT_TRUE(ReadingProfiles::neededFor(-1, BookFormat::Epub));
}
