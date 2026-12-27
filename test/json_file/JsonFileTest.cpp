// A JSON file written to the card whole, or not at all (lib/Serialization/JsonFile).
//
// Only settings.json checked that its JSON had serialised in full. koreader.json, wifi.json,
// opds.json, the auto-sync state, both weather files and the OPDS discovery cache wrote whatever the
// String held: on a heap with no block big enough, ArduinoJson's String writer stops appending
// without an error, and the short JSON replaced a complete file. wifi.json is rewritten right after a
// connect, the C3's tightest moment, and a cut one loses every saved network.
// After matcha-reader PR #315 and PR #508 by Eszter Schuffert.
#include <ArduinoJson.h>
#include <FailedSaves.h>
#include <JsonFile.h>
#include <WeatherSettingsStore.h>
#include <gtest/gtest.h>

#include <cstdlib>
#include <string>

#include "HalStorage.h"

namespace {

constexpr char kPath[] = "/.crosspoint/test.json";
constexpr char kWeatherPath[] = "/.crosspoint/weather_settings.json";
constexpr size_t kNoLimit = static_cast<size_t>(-1);

// Grants the first `allowed` allocations, then refuses every one after: a heap that runs out while
// a document is filled.
class RefusingAllocator : public ArduinoJson::Allocator {
 public:
  explicit RefusingAllocator(const int allowed) : allowed_(allowed) {}
  void* allocate(const size_t size) override { return allowed_-- > 0 ? std::malloc(size) : nullptr; }
  void deallocate(void* ptr) override { std::free(ptr); }
  void* reallocate(void* ptr, const size_t size) override { return allowed_-- > 0 ? std::realloc(ptr, size) : nullptr; }

 private:
  int allowed_;
};

void fill(JsonDocument& doc) {
  doc["lastConnectedSsid"] = std::string("Home network");
  JsonArray networks = doc["credentials"].to<JsonArray>();
  for (int i = 0; i < 4; i++) {
    JsonObject network = networks.add<JsonObject>();
    network["ssid"] = std::string("network-") + std::to_string(i);
    network["password_obf"] = std::string(40, static_cast<char>('a' + i));
  }
}

std::string serialised(const JsonDocument& doc) {
  std::string out;
  serializeJson(doc, out);
  return out;
}

class JsonFileTest : public ::testing::Test {
 protected:
  void SetUp() override {
    json_file_fixture::state = {};
    String::growLimit() = kNoLimit;
    FailedSaves::take();  // one noted by the test before
  }
  void TearDown() override { String::growLimit() = kNoLimit; }
};

// One of the stores: its location is not lost to a card error at the start. (The first test, before any that loads it:
// a store that has been read once is not guarded again.)
TEST_F(JsonFileTest, TheWeatherLocationOutlivesACardError) {
  auto& store = WeatherSettingsStore::getInstance();
  store.setLocation(52520000, 13405000, "Berlin");
  ASSERT_TRUE(store.saveToFile());
  const std::string saved = json_file_fixture::state.files[kWeatherPath];
  store.clearLocation();                   // as a start finds it
  json_file_fixture::state.failReads = 2;  // a load reads twice
  EXPECT_FALSE(store.loadFromFile());
  store.setForecastDays(2);
  EXPECT_FALSE(store.saveToFile());
  EXPECT_EQ(json_file_fixture::state.files[kWeatherPath], saved);
  EXPECT_TRUE(store.loadFromFile());
  EXPECT_EQ(store.getLocationName(), "Berlin");
}

// The premise: a String that cannot grow ends short, and nothing says so.
TEST_F(JsonFileTest, AStringThatCannotGrowEndsShortWithoutAnError) {
  JsonDocument doc;
  fill(doc);
  String::growLimit() = 100;
  String json;
  serializeJson(doc, json);
  EXPECT_LT(json.length(), measureJson(doc));
  EXPECT_FALSE(doc.overflowed());
}

TEST_F(JsonFileTest, AWholeDocumentIsWritten) {
  JsonDocument doc;
  fill(doc);
  ASSERT_TRUE(JsonFile::save("TEST", kPath, doc));
  EXPECT_EQ(json_file_fixture::state.writes, 1);
  EXPECT_EQ(json_file_fixture::state.files[kPath], serialised(doc));
}

TEST_F(JsonFileTest, AStringThatFellShortLeavesTheFileAsItWas) {
  json_file_fixture::state.files[kPath] = "{\"previous\":true}";
  JsonDocument doc;
  fill(doc);
  String::growLimit() = 100;
  EXPECT_FALSE(JsonFile::save("TEST", kPath, doc));
  EXPECT_EQ(json_file_fixture::state.writes, 0);
  EXPECT_EQ(json_file_fixture::state.files[kPath], "{\"previous\":true}");
}

// Short by a single byte is short.
TEST_F(JsonFileTest, OneByteShortIsRefused) {
  JsonDocument doc;
  fill(doc);
  String::growLimit() = measureJson(doc) - 1;
  String json;
  EXPECT_FALSE(JsonFile::serializeWhole("TEST", kPath, doc, json));
  String::growLimit() = measureJson(doc);
  String whole;
  EXPECT_TRUE(JsonFile::serializeWhole("TEST", kPath, doc, whole));
  EXPECT_EQ(std::string(whole.c_str()), serialised(doc));
}

// The document itself ran out of memory: a key it could not store would be missing from the file.
TEST_F(JsonFileTest, AnOverflowedDocumentLeavesTheFileAsItWas) {
  json_file_fixture::state.files[kPath] = "{\"previous\":true}";
  RefusingAllocator allocator(1);
  JsonDocument doc(&allocator);
  fill(doc);
  ASSERT_TRUE(doc.overflowed());
  EXPECT_FALSE(JsonFile::save("TEST", kPath, doc));
  EXPECT_EQ(json_file_fixture::state.writes, 0);
  EXPECT_EQ(json_file_fixture::state.files[kPath], "{\"previous\":true}");
}

// One of the stores that wrote the String unchecked: on a heap where the String cannot grow, the
// weather settings on the card stay as they were.
TEST_F(JsonFileTest, WeatherSettingsAreNotCutShort) {
  auto& store = WeatherSettingsStore::getInstance();
  store.setLocation(52520000, 13405000, "Berlin");
  store.setForecastDays(5);
  ASSERT_TRUE(store.saveToFile());
  const std::string saved = json_file_fixture::state.files[kWeatherPath];
  ASSERT_NE(saved.find("\"Berlin\""), std::string::npos) << saved;

  store.setLocation(48137000, 11575000, "Munich");
  String::growLimit() = 40;
  EXPECT_FALSE(store.saveToFile());
  EXPECT_EQ(json_file_fixture::state.files[kWeatherPath], saved);
}

// A store whose file could not be read at the start came up on its defaults, and its next save put them over the file.
// The names of the files differ from test to test: load() keeps what it knows of one for the whole run.
class JsonFileGuardTest : public JsonFileTest {
 protected:
  static constexpr char kContent[] = "{\"n\":7}";
  // Fails every read of one load(), which reads twice.
  static void failOneLoad() { json_file_fixture::state.failReads = 2; }
  static bool saveOne(const char* path) {
    JsonDocument doc;
    doc["n"] = 1;
    return JsonFile::save("TEST", path, doc);
  }
};

TEST_F(JsonFileGuardTest, AFileThatIsNotThereIsAFirstStart) {
  static constexpr char kFile[] = "/.crosspoint/first.json";
  JsonDocument doc;
  EXPECT_EQ(JsonFile::load("TEST", kFile, doc), JsonFile::Loaded::None);
  EXPECT_TRUE(saveOne(kFile));
  EXPECT_EQ(json_file_fixture::state.files[kFile], "{\"n\":1}");
}

TEST_F(JsonFileGuardTest, OneBadReadIsTriedAgain) {
  static constexpr char kFile[] = "/.crosspoint/once.json";
  json_file_fixture::state.files[kFile] = kContent;
  json_file_fixture::state.failReads = 1;
  JsonDocument doc;
  EXPECT_EQ(JsonFile::load("TEST", kFile, doc), JsonFile::Loaded::Yes);
  EXPECT_EQ(doc["n"].as<int>(), 7);
  json_file_fixture::state.failLookUps = 1;
  EXPECT_EQ(JsonFile::load("TEST", kFile, doc), JsonFile::Loaded::Yes);
  EXPECT_EQ(doc["n"].as<int>(), 7);
}

TEST_F(JsonFileGuardTest, AFileThatCouldNotBeReadIsNotSavedOver) {
  static constexpr char kFile[] = "/.crosspoint/unread.json";
  json_file_fixture::state.files[kFile] = kContent;
  failOneLoad();
  JsonDocument doc;
  EXPECT_EQ(JsonFile::load("TEST", kFile, doc), JsonFile::Loaded::Unread);
  EXPECT_TRUE(doc.isNull());
  EXPECT_FALSE(FailedSaves::take());
  EXPECT_FALSE(saveOne(kFile));
  EXPECT_FALSE(saveOne(kFile));
  EXPECT_TRUE(FailedSaves::take()) << "or the change would be gone at the next start without a word";
  EXPECT_FALSE(FailedSaves::take()) << "said once";
  EXPECT_EQ(json_file_fixture::state.files[kFile], kContent);
  // Read at last (File Transfer loads wifi.json again), the store holds it and saves as ever.
  EXPECT_EQ(JsonFile::load("TEST", kFile, doc), JsonFile::Loaded::Yes);
  EXPECT_TRUE(saveOne(kFile));
  EXPECT_EQ(json_file_fixture::state.files[kFile], "{\"n\":1}");
  EXPECT_FALSE(FailedSaves::take());
}

TEST_F(JsonFileGuardTest, NorOneTheCardCouldNotLookFor) {
  static constexpr char kFile[] = "/.crosspoint/unfound.json";
  json_file_fixture::state.files[kFile] = kContent;
  json_file_fixture::state.failLookUps = 2;
  JsonDocument doc;
  EXPECT_EQ(JsonFile::load("TEST", kFile, doc), JsonFile::Loaded::Unread);
  EXPECT_FALSE(saveOne(kFile));
  json_file_fixture::state.failLookUps = 2;
  EXPECT_FALSE(saveOne(kFile)) << "still not known to be there";
  EXPECT_EQ(json_file_fixture::state.files.size(), 1u);
  EXPECT_EQ(json_file_fixture::state.files[kFile], kContent);
}

TEST_F(JsonFileGuardTest, NorOneThereWasNoMemoryFor) {
  static constexpr char kFile[] = "/.crosspoint/nomemory.json";
  json_file_fixture::state.files[kFile] = kContent;
  String::growLimit() = 3;
  JsonDocument doc;
  EXPECT_EQ(JsonFile::load("TEST", kFile, doc), JsonFile::Loaded::Unread);
  String::growLimit() = kNoLimit;
  EXPECT_FALSE(saveOne(kFile));
  EXPECT_EQ(json_file_fixture::state.files[kFile], kContent);
}

// Not there after all: nothing to keep.
TEST_F(JsonFileGuardTest, AFileFoundMissingLaterIsAFirstStart) {
  static constexpr char kFile[] = "/.crosspoint/absent.json";
  json_file_fixture::state.failLookUps = 2;
  JsonDocument doc;
  EXPECT_EQ(JsonFile::load("TEST", kFile, doc), JsonFile::Loaded::Unread);
  EXPECT_TRUE(saveOne(kFile));
  EXPECT_EQ(json_file_fixture::state.files[kFile], "{\"n\":1}");
}

// A file gone bad for good must not keep the reader from saving: it goes aside, and the first one put there stays.
TEST_F(JsonFileGuardTest, AFileThatCanNeverBeReadIsPutAside) {
  static constexpr char kFile[] = "/.crosspoint/bad.json";
  static constexpr char kAside[] = "/.crosspoint/bad.json.unread";
  json_file_fixture::state.files[kFile] = kContent;
  JsonDocument doc;
  json_file_fixture::state.failReads = 4;
  EXPECT_EQ(JsonFile::load("TEST", kFile, doc), JsonFile::Loaded::Unread);
  EXPECT_TRUE(saveOne(kFile));
  EXPECT_EQ(json_file_fixture::state.files[kFile], "{\"n\":1}");
  EXPECT_EQ(json_file_fixture::state.files[kAside], kContent);
  EXPECT_TRUE(saveOne(kFile));
  EXPECT_EQ(json_file_fixture::state.files[kAside], kContent);
}

TEST_F(JsonFileGuardTest, ASecondOnePutAsideLeavesTheFirst) {
  static constexpr char kFile[] = "/.crosspoint/twice.json";
  static constexpr char kAside[] = "/.crosspoint/twice.json.unread";
  static constexpr char kAside2[] = "/.crosspoint/twice.json.unread2";
  json_file_fixture::state.files[kFile] = "{\"n\":8}";
  json_file_fixture::state.files[kAside] = kContent;
  JsonDocument doc;
  json_file_fixture::state.failReads = 4;
  EXPECT_EQ(JsonFile::load("TEST", kFile, doc), JsonFile::Loaded::Unread);
  EXPECT_TRUE(saveOne(kFile));
  EXPECT_EQ(json_file_fixture::state.files[kFile], "{\"n\":1}");
  EXPECT_EQ(json_file_fixture::state.files[kAside], kContent);
  EXPECT_EQ(json_file_fixture::state.files[kAside2], "{\"n\":8}");
}

// One more failure at the save is no reason to put it aside: the next read may give it.
TEST_F(JsonFileGuardTest, AFileIsReadTwiceBeforeItIsPutAside) {
  static constexpr char kFile[] = "/.crosspoint/patience.json";
  json_file_fixture::state.files[kFile] = kContent;
  JsonDocument doc;
  json_file_fixture::state.failReads = 3;
  EXPECT_EQ(JsonFile::load("TEST", kFile, doc), JsonFile::Loaded::Unread);
  EXPECT_FALSE(saveOne(kFile));
  EXPECT_EQ(json_file_fixture::state.files.size(), 1u);
  EXPECT_EQ(json_file_fixture::state.files[kFile], kContent);
}

// Neither one that cannot be moved, nor one whose place aside the card cannot look for.
TEST_F(JsonFileGuardTest, AFileThatCannotBePutAsideIsNotSavedOver) {
  static constexpr char kFile[] = "/.crosspoint/stuck.json";
  JsonDocument doc;
  json_file_fixture::state.files[kFile] = kContent;
  json_file_fixture::state.failReads = 4;
  EXPECT_EQ(JsonFile::load("TEST", kFile, doc), JsonFile::Loaded::Unread);
  json_file_fixture::state.failRenames = 1;
  EXPECT_FALSE(saveOne(kFile));
  EXPECT_EQ(json_file_fixture::state.files.size(), 1u);
  EXPECT_EQ(json_file_fixture::state.files[kFile], kContent);

  json_file_fixture::state.failReads = 2;
  json_file_fixture::state.failLookUpsOf = std::string(kFile) + ".unread";
  EXPECT_FALSE(saveOne(kFile));
  EXPECT_EQ(json_file_fixture::state.files.size(), 1u);
  EXPECT_EQ(json_file_fixture::state.files[kFile], kContent);
}

// Loaded again, there is no such file, or none worth keeping: the store saves from then on.
TEST_F(JsonFileGuardTest, ALaterLoadThatFindsNothingToKeepLetsTheStoreSave) {
  static constexpr char kGone[] = "/.crosspoint/gone.json";
  static constexpr char kFile[] = "/.crosspoint/broke.json";
  JsonDocument doc;
  for (const char* const path : {kGone, kFile}) {
    json_file_fixture::state.files[path] = kContent;
    failOneLoad();
    EXPECT_EQ(JsonFile::load("TEST", path, doc), JsonFile::Loaded::Unread);
    EXPECT_FALSE(saveOne(path));
  }
  json_file_fixture::state.files.erase(kGone);
  json_file_fixture::state.files[kFile] = "{\"n\":";
  EXPECT_EQ(JsonFile::load("TEST", kGone, doc), JsonFile::Loaded::None);
  EXPECT_EQ(JsonFile::load("TEST", kFile, doc), JsonFile::Loaded::Broken);
  for (const char* const path : {kGone, kFile}) {
    EXPECT_TRUE(saveOne(path));
    EXPECT_EQ(json_file_fixture::state.files[path], "{\"n\":1}");
  }
}

// A file no store holds (lcp.json, the plugin approvals) is read before each change to it.
TEST_F(JsonFileGuardTest, AChangeWaitsForAFileThatCanStillBeRead) {
  static constexpr char kFile[] = "/.crosspoint/change.json";
  JsonDocument doc;
  EXPECT_TRUE(JsonFile::readToChange("TEST", kFile, doc)) << "there is none yet";
  json_file_fixture::state.files[kFile] = kContent;
  EXPECT_TRUE(JsonFile::readToChange("TEST", kFile, doc));
  EXPECT_EQ(doc["n"].as<int>(), 7);

  json_file_fixture::state.failReads = 2;  // one read() of it
  EXPECT_FALSE(JsonFile::readToChange("TEST", kFile, doc));
  EXPECT_TRUE(doc.isNull());
  EXPECT_EQ(json_file_fixture::state.files.size(), 1u);
  EXPECT_EQ(json_file_fixture::state.files[kFile], kContent);

  json_file_fixture::state.failReads = 4;  // and the two after it
  EXPECT_TRUE(JsonFile::readToChange("TEST", kFile, doc));
  EXPECT_TRUE(doc.isNull());
  EXPECT_EQ(json_file_fixture::state.files.count(kFile), 0u);
  EXPECT_EQ(json_file_fixture::state.files[std::string(kFile) + ".unread"], kContent);
}

// What it says is not JSON: there is nothing in it to keep, and the reader must be able to save again.
TEST_F(JsonFileGuardTest, ABrokenFileIsSavedOver) {
  static constexpr char kFile[] = "/.crosspoint/broken.json";
  json_file_fixture::state.files[kFile] = "{\"n\":";
  JsonDocument doc;
  EXPECT_EQ(JsonFile::load("TEST", kFile, doc), JsonFile::Loaded::Broken);
  EXPECT_TRUE(saveOne(kFile));
  EXPECT_EQ(json_file_fixture::state.files[kFile], "{\"n\":1}");
}

// Nobody has looked into one that is too long, and it may be all right: what it says is kept.
TEST_F(JsonFileGuardTest, AFileTooLongToReadIsPutAside) {
  static constexpr char kFile[] = "/.crosspoint/long.json";
  const std::string content = "{\"n\":7" + std::string(50000, ' ') + "}";
  json_file_fixture::state.files[kFile] = content;
  JsonDocument doc;
  EXPECT_EQ(JsonFile::load("TEST", kFile, doc), JsonFile::Loaded::Unread);
  EXPECT_TRUE(saveOne(kFile));
  EXPECT_EQ(json_file_fixture::state.files[kFile], "{\"n\":1}");
  EXPECT_EQ(json_file_fixture::state.files[std::string(kFile) + ".unread"], content);
}

// The store holds what an earlier load gave it, and a later one that fails changes nothing.
TEST_F(JsonFileGuardTest, ALaterLoadThatFailsKeepsTheStoreSaving) {
  static constexpr char kFile[] = "/.crosspoint/later.json";
  json_file_fixture::state.files[kFile] = kContent;
  JsonDocument doc;
  EXPECT_EQ(JsonFile::load("TEST", kFile, doc), JsonFile::Loaded::Yes);
  failOneLoad();
  EXPECT_EQ(JsonFile::load("TEST", kFile, doc), JsonFile::Loaded::Unread);
  EXPECT_TRUE(saveOne(kFile));
  EXPECT_EQ(json_file_fixture::state.files[kFile], "{\"n\":1}");
}

// read() is for one that is no store of the file: it takes no part in this.
TEST_F(JsonFileGuardTest, AReadAloneGuardsNothing) {
  static constexpr char kFile[] = "/.crosspoint/read.json";
  json_file_fixture::state.files[kFile] = kContent;
  failOneLoad();
  JsonDocument doc;
  EXPECT_EQ(JsonFile::read("TEST", kFile, doc), JsonFile::Loaded::Unread);
  EXPECT_TRUE(saveOne(kFile));
}

void saveNumber(const int n) {
  JsonDocument doc;
  doc["n"] = n;
  JsonFile::save("TEST", kPath, doc);
}

// What the stores read after the boot that follows a cut: the recovery, then the file if it exists.
std::string afterRestart() {
  json_file_fixture::state.cutAfter = -1;
  JsonFile::recoverCutSaves("/.crosspoint");
  return Storage.exists(kPath) ? Storage.readFile(kPath).c_str() : "";
}

TEST_F(JsonFileTest, RecoveryPutsBackAFileLeftAsItsBackup) {
  auto& files = json_file_fixture::state.files;
  files["/.crosspoint/wifi.json.bak"] = "{\"n\":1}";
  files["/.crosspoint/opds.json.bak"] = "{\"n\":2}";
  JsonFile::recoverCutSaves("/.crosspoint");
  const std::map<std::string, std::string> expected = {{"/.crosspoint/wifi.json", "{\"n\":1}"},
                                                       {"/.crosspoint/opds.json", "{\"n\":2}"}};
  EXPECT_EQ(files, expected);
}

// The file is the later of the two, and the backup would outlive its removal.
TEST_F(JsonFileTest, RecoveryKeepsTheFileAndDropsItsBackup) {
  auto& files = json_file_fixture::state.files;
  files[kPath] = "{\"n\":2}";
  files[std::string(kPath) + ".bak"] = "{\"n\":1}";
  JsonFile::recoverCutSaves("/.crosspoint");
  const std::map<std::string, std::string> expected = {{kPath, "{\"n\":2}"}};
  EXPECT_EQ(files, expected);
}

// Only what writeFile() leaves of a JSON file: settings.bin.bak is the settings of a firmware from before
// settings.json, and the other folders are not searched.
TEST_F(JsonFileTest, RecoveryLeavesOtherFilesAlone) {
  auto& files = json_file_fixture::state.files;
  files["/.crosspoint/settings.bin.bak"] = "old";
  files["/.crosspoint/settings.json.old"] = "copy";
  files["/.crosspoint/opds.json.tmp"] = "half";
  files["/.crosspoint/epub_1/x.json.bak"] = "book";
  files["/notes.json.bak"] = "mine";
  const auto before = files;
  JsonFile::recoverCutSaves("/.crosspoint");
  EXPECT_EQ(files, before);
}

// A save cut after any of its steps is read at the next boot as the old text or the new one, and the next
// save goes through and leaves neither sibling.
TEST_F(JsonFileTest, ASaveCutAnywhereLosesNeitherTextNorTheNextSave) {
  bool sawMissing = false;
  for (int step = 0; step <= 4; ++step) {
    SCOPED_TRACE(testing::Message() << "cut after " << step);
    json_file_fixture::state = {};
    saveNumber(1);
    json_file_fixture::state.cutAfter = step;
    saveNumber(2);
    sawMissing |= json_file_fixture::state.files.count(kPath) == 0;
    const std::string text = afterRestart();
    EXPECT_TRUE(text == "{\"n\":1}" || text == "{\"n\":2}") << text;
    EXPECT_EQ(json_file_fixture::state.files.count(std::string(kPath) + ".bak"), 0u);

    saveNumber(3);
    EXPECT_EQ(json_file_fixture::state.files[kPath], "{\"n\":3}");
    EXPECT_EQ(json_file_fixture::state.files.size(), 1u);
  }
  EXPECT_TRUE(sawMissing);  // or no cut reached the state this is about
}

// A store over it: a save cut while its file is aside used to start the reader without a location, and the
// next save made that permanent.
TEST_F(JsonFileTest, WeatherSettingsOutliveACutSave) {
  auto& store = WeatherSettingsStore::getInstance();
  store.setLocation(52520000, 13405000, "Berlin");
  ASSERT_TRUE(store.saveToFile());
  store.setLocation(48137000, 11575000, "Munich");
  json_file_fixture::state.cutAfter = 2;  // the new text written, the old file set aside
  EXPECT_FALSE(store.saveToFile());
  ASSERT_EQ(json_file_fixture::state.files.count(kWeatherPath), 0u);

  afterRestart();
  store.setLocation(0, 0, "");  // a fresh start
  ASSERT_TRUE(store.loadFromFile());
  EXPECT_EQ(store.getLocationName(), "Berlin");
}

}  // namespace
