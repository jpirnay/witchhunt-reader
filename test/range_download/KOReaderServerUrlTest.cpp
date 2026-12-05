// Host tests: the KOReader sync server a stored URL names, and whether the stored login may stay when
// the URL changes. The login goes to the server with every sync (x-auth-user, x-auth-key), and the web
// API never returns the password, so whoever moves the URL to another server could not see that the
// next sync hands it the login. Built into RangeDownloadTest for SecureHttpClient and its stubs.

#include <KOReaderServerUrl.h>
#include <gtest/gtest.h>

namespace {

TEST(KOReaderServerUrl, AnEmptyUrlIsThePublicServer) {
  EXPECT_EQ(KOReaderServerUrl::base(""), "https://sync.koreader.rocks:443");
}

TEST(KOReaderServerUrl, AUrlWithoutASchemeIsHttp) {
  EXPECT_EQ(KOReaderServerUrl::base("192.168.1.5:7200"), "http://192.168.1.5:7200");
}

TEST(KOReaderServerUrl, ItLosesItsTrailingSlashes) {
  EXPECT_EQ(KOReaderServerUrl::base("https://sync.example//"), "https://sync.example");
}

TEST(KOReaderServerUrl, AMistypedSchemeIsRepaired) {
  EXPECT_EQ(KOReaderServerUrl::base("https:/sync.example"), "https://sync.example");
}

TEST(KOReaderServerUrl, AMoveOnTheSameServerKeepsTheLogin) {
  EXPECT_TRUE(KOReaderServerUrl::keepsLogin("https://sync.example", "https://sync.example/"));
  EXPECT_TRUE(KOReaderServerUrl::keepsLogin("https://sync.example", "https://SYNC.example/api"));
  EXPECT_TRUE(KOReaderServerUrl::keepsLogin("http://sync.example", "https://sync.example"));
  EXPECT_TRUE(KOReaderServerUrl::keepsLogin("192.168.1.5:7200", "http://192.168.1.5:7200/"));
  // The public server, named or left empty.
  EXPECT_TRUE(KOReaderServerUrl::keepsLogin("", "https://sync.koreader.rocks"));
}

// A save that leaves the URL as it was moves nothing, even a URL no request can be made to.
TEST(KOReaderServerUrl, AnUnchangedUrlKeepsTheLogin) {
  EXPECT_TRUE(KOReaderServerUrl::keepsLogin("http://", "http://"));
  EXPECT_TRUE(KOReaderServerUrl::keepsLogin("https:/sync.example", "https://sync.example"));
}

TEST(KOReaderServerUrl, AMoveToAnotherServerDropsTheLogin) {
  EXPECT_FALSE(KOReaderServerUrl::keepsLogin("https://sync.example", "https://attacker.example"));
  EXPECT_FALSE(KOReaderServerUrl::keepsLogin("", "https://attacker.example"));
  EXPECT_FALSE(KOReaderServerUrl::keepsLogin("https://sync.example", ""));
  EXPECT_FALSE(KOReaderServerUrl::keepsLogin("http://192.168.1.5:7200", "http://192.168.1.5:7201"));
  // https never hands it to plain http, not even on the same host.
  EXPECT_FALSE(KOReaderServerUrl::keepsLogin("https://sync.example", "http://sync.example"));
}

}  // namespace
