// lcp::parseLicense: the fields of a license document the unlock needs, found where the LCP
// specification puts them and nowhere else.
#include <LcpLicense.h>
#include <gtest/gtest.h>

#include <string>

namespace {

// The shape of the LCP specification's example license (Readium LCP 1.0, section 3.2), cut down.
const std::string kLicense = R"({
  "id": "ef15e740-697f-11e3-949a-0800200c9a66",
  "issued": "2013-11-04T01:08:15+01:00",
  "provider": "https://www.imaginaryebookretailer.com",
  "encryption": {
    "profile": "http://readium.org/lcp/basic-profile",
    "content_key": {
      "algorithm": "http://www.w3.org/2001/04/xmlenc#aes256-cbc",
      "encrypted_value": "/k8RpXqf4E2WEunCp76E8PjhS051NXwAXeTD1ioazYxCRGvHLAck/KQ3cCh5JxDmCK0nRLyAxs1X0aA3z55boQ=="
    },
    "user_key": {
      "algorithm": "http://www.w3.org/2001/04/xmlenc#sha256",
      "text_hint": "Enter your email address",
      "key_check": "jJEjUDipHK3OjGt6kFq7dcOLZuicQFUYwQ+TYkAIWKm6Xv6kpHFhF7LOkUK/Owww"
    }
  },
  "links": [
    {"rel": "publication", "href": "https://www.example.com/file.epub", "type": "application/epub+zip",
     "id": "not-the-license-id"},
    {"rel": "hint", "href": "https://www.example.com/passphraseHint", "type": "text/html"}
  ],
  "user": {"id": "d9f298a7-7f34-49e7-8aae-4378ecb1d597", "encrypted": ["email"]},
  "signature": {"algorithm": "http://www.w3.org/2001/04/xmldsig-more#rsa-sha256",
                "certificate": "MIIDEjCCAfoCCQDwMOjkYYOjPjANBgkqhkiG9w0BAQUFADBLMQswCQYD",
                "value": "q/3IInic9c/EaJHyG1Kkqk5v1zlJNsiQBmxz4lykhyD3dA2jg2ZzrOenYU9GxP/xhe5H5Kt2WaJ/hnt8+GWrEx1QOwnNEij5CmIpZ63yRNKnFS5rSRnDMYmQT/fkUYco7BUi7MPPU6OFf4+kaToNWl8m/ZlMxDcS3BZnVhSEKzUNQn1f2y3sUcXjes7wHbImDc6dRthbL/E+assh5HEqakrDuA4lM8XNfukEYQJnivqhqMLOGM33RnS5nZKrPPK/c5F/vGjJWWa6NNpRMH2O3wUmTbDGYoTQEsyRPUm4/YBM1q94IU2JfZp+n+QzEuZbV3D1vMN/l9jB2iK7KUQQsqpZgtE0fyp1qKhfX2GZQZVfoXhuaOFSZgLWCAg54/Rlg1W9AwoN7Z6+RNdpS4UEvKqNIFgrVNOKG3cESX7Y1g2E61ZQ0RUv+/K2xjeNsdtA2XCv7Ruqvej7QWzoMvdPjQ=="}
})";

lcp::License parsed(const std::string& json) {
  lcp::License license;
  license.id = "stale";  // parseLicense() starts over
  lcp::parseLicense(json.data(), json.size(), &license);
  return license;
}

}  // namespace

TEST(LcpLicense, ReadsWhatTheUnlockNeeds) {
  lcp::License license;
  ASSERT_TRUE(lcp::parseLicense(kLicense.data(), kLicense.size(), &license));
  EXPECT_EQ(license.id, "ef15e740-697f-11e3-949a-0800200c9a66");  // not the publication link's "id"
  EXPECT_EQ(license.provider, "https://www.imaginaryebookretailer.com");
  EXPECT_EQ(license.profile, "http://readium.org/lcp/basic-profile");
  EXPECT_EQ(license.hint, "Enter your email address");
  EXPECT_TRUE(license.hasContentKey);
  EXPECT_TRUE(license.hasKeyCheck);
}

TEST(LcpLicense, WithoutAKeyCheckItIsNoLicense) {
  std::string json = kLicense;
  json.replace(json.find("\"key_check\""), 11, "\"key_chekk\"");
  lcp::License license;
  EXPECT_FALSE(lcp::parseLicense(json.data(), json.size(), &license));
  EXPECT_FALSE(license.hasKeyCheck);
}

TEST(LcpLicense, WithoutAContentKeyItIsNoLicense) {
  std::string json = kLicense;
  json.replace(json.find("\"encrypted_value\""), 17, "\"encrypted_valu\"");
  EXPECT_FALSE(parsed(json).valid());
}

TEST(LcpLicense, FieldsOutsideTheirPlaceAreNotTaken) {
  // A provider in "user", a hint under content_key: neither is where a license keeps them.
  const std::string json = R"({"id": "x", "user": {"provider": "https://wrong.example"},
    "encryption": {"content_key": {"encrypted_value": "a", "text_hint": "wrong"},
                   "user_key": {"key_check": "b"}}})";
  const lcp::License license = parsed(json);
  EXPECT_TRUE(license.valid());
  EXPECT_EQ(license.provider, "");
  EXPECT_EQ(license.hint, "");
}

TEST(LcpLicense, AHintIsDecodedAndALongOneCutOnACharacter) {
  const std::string escaped = R"({"id": "x", "encryption": {"content_key": {"encrypted_value": "a"},
    "user_key": {"key_check": "b", "text_hint": "Votre adresse électronique"}}})";
  EXPECT_EQ(parsed(escaped).hint, "Votre adresse \xC3\xA9lectronique");

  // Longer than the tokenizer's 512 bytes: its start is still the prompt, at most 256 bytes and
  // never half a character.
  std::string longHint = "a";
  for (int i = 0; i < 400; ++i) longHint += "\xC3\xA9";
  const std::string json = R"({"id": "x", "encryption": {"content_key": {"encrypted_value": "a"},
    "user_key": {"key_check": "b", "text_hint": ")" +
                           longHint + R"("}}})";
  const lcp::License license = parsed(json);
  EXPECT_TRUE(license.valid());
  EXPECT_EQ(license.hint.size(), 255u);  // "a" and 127 whole characters
  EXPECT_EQ(license.hint, longHint.substr(0, 255));
}

TEST(LcpLicense, MalformedJsonIsNoLicense) {
  // Cut after every field it wants: what it read is whole, but the document is not.
  const std::string truncated = kLicense.substr(0, kLicense.find("\"links\""));
  lcp::License license;
  EXPECT_FALSE(lcp::parseLicense(truncated.data(), truncated.size(), &license));
  EXPECT_FALSE(lcp::parseLicense("[]", 2, &license));
  EXPECT_FALSE(lcp::parseLicense("{\"id\": ", 7, &license));
}
