// A JSON file written to the card whole, or not at all (lib/Serialization/JsonFile).
//
// Only settings.json checked that its JSON had serialised in full. koreader.json, wifi.json,
// opds.json, the auto-sync state, both weather files and the OPDS discovery cache wrote whatever the
// String held: on a heap with no block big enough, ArduinoJson's String writer stops appending
// without an error, and the short JSON replaced a complete file. wifi.json is rewritten right after a
// connect, the C3's tightest moment, and a cut one loses every saved network.
// After matcha-reader PR #315 and PR #508 by Eszter Schuffert.
#include <ArduinoJson.h>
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
  }
  void TearDown() override { String::growLimit() = kNoLimit; }
};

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
