// Host tests: where an OPDS catalog's login may go. The browser asks before every request (a feed's
// links may name any host), and the web API asks before an edit keeps the stored password for an
// entry whose URL changed. Built into RangeDownloadTest for SecureHttpClient and its stubs.

#include <OpdsLoginScope.h>
#include <gtest/gtest.h>

namespace {

TEST(OpdsLoginScope, ItReachesTheCatalogsOwnOrigin) {
  EXPECT_TRUE(OpdsLoginScope::reaches("https://opds.example/opds", "https://opds.example/opds/books/1.epub"));
  EXPECT_TRUE(OpdsLoginScope::reaches("https://opds.example/opds", "https://opds.example/covers/1.jpg"));
}

TEST(OpdsLoginScope, AFeedLinkToAnotherHostGetsNone) {
  EXPECT_FALSE(OpdsLoginScope::reaches("https://opds.example/opds", "https://cdn.example/1.epub"));
  EXPECT_FALSE(OpdsLoginScope::reaches("https://opds.example/opds", "https://opds.example:8443/opds"));
}

// Every request is built from the stored URL with UrlUtils::buildUrl(), which reads a URL without a
// scheme as http: the comparison reads it the same way.
TEST(OpdsLoginScope, AStoredUrlWithoutASchemeIsHttp) {
  EXPECT_TRUE(OpdsLoginScope::reaches("calibre.local:8080/opds", "http://calibre.local:8080/opds/books/1"));
  EXPECT_FALSE(OpdsLoginScope::reaches("calibre.local:8080/opds", "http://elsewhere.local:8080/opds"));
}

// An edit that only moves the catalog on its server keeps the password; one that names another
// server would hand it to that server at the next browse.
TEST(OpdsLoginScope, AnEditKeepsItOnlyOnTheSameOrigin) {
  EXPECT_TRUE(OpdsLoginScope::reaches("https://opds.example/opds", "https://opds.example/catalog/v2"));
  EXPECT_TRUE(OpdsLoginScope::reaches("http://opds.example/opds", "https://opds.example/opds"));
  EXPECT_FALSE(OpdsLoginScope::reaches("https://opds.example/opds", "https://attacker.example/opds"));
  EXPECT_FALSE(OpdsLoginScope::reaches("https://opds.example/opds", "http://opds.example/opds"));
}

}  // namespace
