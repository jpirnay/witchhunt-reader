// LcpStore: the enrolment and the user keys a reader keeps in /.crosspoint/lcp.json, on an in-memory
// card, as the reader of the obfuscation shims (esp_mac.h).
#include <ArduinoJson.h>
#include <HalStorage.h>
#include <LcpStore.h>
#include <ObfuscationUtils.h>
#include <base64.h>
#include <gtest/gtest.h>

#include <string>

namespace {

const std::string kKeyA(64, 'a');
const std::string kKeyB = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";

constexpr uint8_t kOtherReaderKey[6] = {0x70, 0xaf, 0x09, 0x5f, 0x8a, 0x84};

class LcpStoreTest : public ::testing::Test {
 protected:
  void SetUp() override { json_file_fixture::state = {}; }

  static std::string file() { return json_file_fixture::state.files[LcpStore::FILE_PATH]; }

  static JsonDocument document() {
    JsonDocument doc;
    deserializeJson(doc, file());
    return doc;
  }
};

}  // namespace

TEST_F(LcpStoreTest, NothingStoredIsNothingFound) {
  EXPECT_EQ(LcpStore::deviceIdFor("pub"), "");
  EXPECT_EQ(LcpStore::userKeyFor("https://library.example"), "");
  EXPECT_EQ(json_file_fixture::state.writes, 0);
}

TEST_F(LcpStoreTest, AnEnrolmentIsForThePublicKeyItWasGivenFor) {
  ASSERT_TRUE(LcpStore::saveEnrollment("dev-1", "pubA"));
  EXPECT_EQ(LcpStore::deviceIdFor("pubA"), "dev-1");
  // Another key pair (another reader's card, a new device secret): enrol again.
  EXPECT_EQ(LcpStore::deviceIdFor("pubB"), "");

  LcpStore::forgetEnrollment();
  EXPECT_EQ(LcpStore::deviceIdFor("pubA"), "");
}

TEST_F(LcpStoreTest, AUserKeyIsKeptPerLibraryAndNotInTheClear) {
  LcpStore::rememberUserKey("https://a.example", kKeyA);
  LcpStore::rememberUserKey("https://b.example", kKeyB);
  EXPECT_EQ(LcpStore::userKeyFor("https://a.example"), kKeyA);
  EXPECT_EQ(LcpStore::userKeyFor("https://b.example"), kKeyB);
  EXPECT_EQ(LcpStore::userKeyFor("https://c.example"), "");
  EXPECT_EQ(file().find(kKeyB), std::string::npos);
  EXPECT_EQ(document()["keyId"].as<std::string>(), obfuscation::deviceKeyId());

  // A new passphrase replaces the old; the enrolment beside them stays.
  ASSERT_TRUE(LcpStore::saveEnrollment("dev-1", "pubA"));
  LcpStore::rememberUserKey("https://a.example", kKeyB);
  EXPECT_EQ(LcpStore::userKeyFor("https://a.example"), kKeyB);
  EXPECT_EQ(LcpStore::deviceIdFor("pubA"), "dev-1");
}

TEST_F(LcpStoreTest, OnlyAUserKeyIsKept) {
  LcpStore::rememberUserKey("https://a.example", "not a key");
  LcpStore::rememberUserKey("", kKeyA);
  LcpStore::rememberUserKey("https://a.example", std::string(64, 'G'));
  EXPECT_EQ(json_file_fixture::state.writes, 0);
}

TEST_F(LcpStoreTest, TheLibraryRememberedLongestAgoMakesRoom) {
  for (int i = 0; i < 17; ++i) LcpStore::rememberUserKey("https://lib" + std::to_string(i) + ".example", kKeyA);
  EXPECT_EQ(document()["providers"].as<JsonObjectConst>().size(), 16u);
  EXPECT_EQ(LcpStore::userKeyFor("https://lib0.example"), "");
  EXPECT_EQ(LcpStore::userKeyFor("https://lib16.example"), kKeyA);

  // Remembered again, a library counts as the newest.
  LcpStore::rememberUserKey("https://lib1.example", kKeyA);
  LcpStore::rememberUserKey("https://lib17.example", kKeyA);
  EXPECT_EQ(LcpStore::userKeyFor("https://lib1.example"), kKeyA);
  EXPECT_EQ(LcpStore::userKeyFor("https://lib2.example"), "");
}

TEST_F(LcpStoreTest, KeysFromAnotherReaderDecodeAndAreSavedAgainUnderThisOne) {
  // A card from another reader: its keys are the base64 of the key XORed with that reader's MAC.
  std::string scrambled = kKeyB;
  obfuscation::xorTransform(scrambled, kOtherReaderKey, sizeof(kOtherReaderKey));
  const std::string encoded =
      base64::encode(reinterpret_cast<const uint8_t*>(scrambled.data()), scrambled.size()).c_str();
  JsonDocument doc;
  doc["v"] = 1;
  doc["keyId"] = "70-af-09-5f-8a-84";
  doc["providers"]["https://a.example"] = encoded;
  std::string json;
  serializeJson(doc, json);
  json_file_fixture::state.files[LcpStore::FILE_PATH] = json;

  EXPECT_EQ(LcpStore::userKeyFor("https://a.example"), kKeyB);

  // The next save re-keys it, or the key id it rewrites would strand it.
  LcpStore::rememberUserKey("https://b.example", kKeyA);
  EXPECT_EQ(document()["keyId"].as<std::string>(), obfuscation::deviceKeyId());
  EXPECT_EQ(LcpStore::userKeyFor("https://a.example"), kKeyB);
  EXPECT_EQ(LcpStore::userKeyFor("https://b.example"), kKeyA);
}

TEST_F(LcpStoreTest, AFileOfAnotherVersionIsNotRead) {
  json_file_fixture::state.files[LcpStore::FILE_PATH] = R"({"v": 2, "deviceId": "dev-1", "publicKey": "pubA"})";
  EXPECT_EQ(LcpStore::deviceIdFor("pubA"), "");
  json_file_fixture::state.files[LcpStore::FILE_PATH] = "not json";
  EXPECT_EQ(LcpStore::deviceIdFor("pubA"), "");
}

// Read for every use, so nothing in RAM stands for it: a card error does not cost the keys, and a file gone bad for
// good does not keep new ones from being saved.
TEST_F(LcpStoreTest, ACardErrorCostsNoKeyAndABadFileIsStartedAnew) {
  LcpStore::rememberUserKey("https://a.example", kKeyA);
  const std::string saved = file();
  json_file_fixture::state.failReads = 2;  // one read of the file
  EXPECT_FALSE(LcpStore::saveEnrollment("dev-1", "pubA"));
  EXPECT_EQ(file(), saved);

  json_file_fixture::state.failReads = 4;  // and the look at it before it goes
  EXPECT_TRUE(LcpStore::saveEnrollment("dev-1", "pubA"));
  EXPECT_EQ(LcpStore::deviceIdFor("pubA"), "dev-1");
  EXPECT_EQ(json_file_fixture::state.files[std::string(LcpStore::FILE_PATH) + ".unread"], saved);
}
