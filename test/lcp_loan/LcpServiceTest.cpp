// The LCP service's messages: what the reader sends to /enroll and /unlock, and what it takes from
// their answers.
#include <LcpService.h>
#include <esp_heap_caps.h>
#include <gtest/gtest.h>

#include <cstring>
#include <string>

TEST(LcpService, Base64IsRfc4648) {
  const auto b64 = [](const char* s) { return lcp::base64(reinterpret_cast<const uint8_t*>(s), strlen(s)); };
  EXPECT_EQ(b64(""), "");
  EXPECT_EQ(b64("f"), "Zg==");
  EXPECT_EQ(b64("fo"), "Zm8=");
  EXPECT_EQ(b64("foo"), "Zm9v");
  EXPECT_EQ(b64("foob"), "Zm9vYg==");
  EXPECT_EQ(b64("fooba"), "Zm9vYmE=");
  EXPECT_EQ(b64("foobar"), "Zm9vYmFy");
  const uint8_t high[] = {0xFB, 0xFF, 0xBF};
  EXPECT_EQ(lcp::base64(high, sizeof(high)), "+/+/");
}

TEST(LcpService, HexIsLowercase) {
  const uint8_t bytes[] = {0x00, 0x0F, 0xA5, 0xFF};
  EXPECT_EQ(lcp::hex(bytes, sizeof(bytes)), "000fa5ff");
}

TEST(LcpService, EnrollRequest) {
  uint8_t key[32];
  for (int i = 0; i < 32; ++i) key[i] = static_cast<uint8_t>(i);
  EXPECT_EQ(lcp::enrollRequest("release-1", key),
            R"({"release_key":"release-1","pubkey":"AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8="})");
}

TEST(LcpService, EnrollResponseGivesAPlainDeviceId) {
  std::string id;
  ASSERT_TRUE(lcp::parseEnrollResponse(R"({"ok": true, "device_id": "dev_01.A-b", "note": "x"})", &id));
  EXPECT_EQ(id, "dev_01.A-b");

  // It goes into later requests as it is, so nothing that would need escaping is taken.
  id = "kept";
  EXPECT_FALSE(lcp::parseEnrollResponse(R"({"device_id": "a\"b"})", &id));
  EXPECT_FALSE(lcp::parseEnrollResponse(R"({"device_id": "a b"})", &id));
  EXPECT_FALSE(lcp::parseEnrollResponse(R"({"device_id": ""})", &id));
  EXPECT_FALSE(lcp::parseEnrollResponse(R"({"device_id": ")" + std::string(65, 'a') + R"("})", &id));
  EXPECT_FALSE(lcp::parseEnrollResponse(R"({"error": "bad release key"})", &id));
  EXPECT_FALSE(lcp::parseEnrollResponse(R"({"device_id": "abc")", &id));  // cut off
  EXPECT_EQ(id, "kept");
  EXPECT_TRUE(lcp::parseEnrollResponse(R"({"device_id": ")" + std::string(64, 'a') + R"("})", &id));
}

TEST(LcpService, UnlockRequestCarriesTheLicenseAsItCame) {
  EXPECT_EQ(lcp::unlockRequest("dev1", "00ff", R"({"id": "lic", "x": [1, 2]})"),
            R"({"device_id":"dev1","user_key":"00ff","license":{"id": "lic", "x": [1, 2]}})");
}

// The license stands in memory already, and a string that cannot have its block restarts the C3 (-fno-exceptions).
TEST(LcpService, UnlockRequestIsEmptyWhereTheHeapHasNoRoomForASecondCopy) {
  const std::string license = "{\"links\":\"" + std::string(6000, 'x') + "\"}";
  const HostLargestFreeBlock heap(6000);
  EXPECT_EQ(lcp::unlockRequest("dev1", "00ff", license), "");
}

TEST(LcpService, UnlockResponse) {
  const std::string response = R"({"content_key": {"epk": "RVBL", "iv": "SVY=", "ct": "Q1Q=", "tag": "VEFH"},
                                   "expires": 1767225600})";
  lcp::WrappedKey key;
  int64_t expiresAt = -1;
  ASSERT_TRUE(lcp::parseUnlockResponse(response, &key, &expiresAt));
  EXPECT_EQ(key.epk, "RVBL");
  EXPECT_EQ(key.iv, "SVY=");
  EXPECT_EQ(key.ct, "Q1Q=");
  EXPECT_EQ(key.tag, "VEFH");
  EXPECT_EQ(expiresAt, 1767225600);
}

TEST(LcpService, AnUnlockWithoutAnEndIsZero) {
  lcp::WrappedKey key;
  int64_t expiresAt = -1;
  ASSERT_TRUE(
      lcp::parseUnlockResponse(R"({"content_key": {"epk": "a", "iv": "b", "ct": "c", "tag": "d"}})", &key, &expiresAt));
  EXPECT_EQ(expiresAt, 0);
  ASSERT_TRUE(lcp::parseUnlockResponse(
      R"({"content_key": {"epk": "a", "iv": "b", "ct": "c", "tag": "d"}, "expires": -5})", &key, &expiresAt));
  EXPECT_EQ(expiresAt, 0);
}

TEST(LcpService, AnUnlockMissingAFieldIsNone) {
  lcp::WrappedKey key;
  int64_t expiresAt = 0;
  EXPECT_FALSE(lcp::parseUnlockResponse(R"({"content_key": {"epk": "a", "iv": "b", "ct": "c"}})", &key, &expiresAt));
  // Longer than any wrapped field: dropped, so the answer is short of one.
  EXPECT_FALSE(lcp::parseUnlockResponse(
      R"({"content_key": {"epk": ")" + std::string(65, 'A') + R"(", "iv": "b", "ct": "c", "tag": "d"}})", &key,
      &expiresAt));
  // Every field there, but the answer cut off before its end.
  EXPECT_FALSE(
      lcp::parseUnlockResponse(R"({"content_key": {"epk": "a", "iv": "b", "ct": "c", "tag": "d"})", &key, &expiresAt));
  EXPECT_FALSE(lcp::parseUnlockResponse(R"({"error": "forbidden"})", &key, &expiresAt));
  EXPECT_FALSE(lcp::parseUnlockResponse("", &key, &expiresAt));
}
