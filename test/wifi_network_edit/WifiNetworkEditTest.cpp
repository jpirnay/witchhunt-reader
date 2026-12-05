// Host tests: the password a web edit of a saved Wi-Fi network stores (src/network/WifiNetworkEdit.h).
// The API never returns a password, so an edit that renames the network without one could not see
// that the reader would offer the stored password to whatever network now carries that name.

#include <gtest/gtest.h>

#include <optional>
#include <string>

#include "network/WifiNetworkEdit.h"

namespace {

TEST(WifiNetworkEdit, APostedPasswordIsStored) {
  EXPECT_EQ(WifiNetworkEdit::password("Home", "stored", "Home", std::string("typed")), "typed");
  EXPECT_EQ(WifiNetworkEdit::password("Home", "stored", "Cafe", std::string("typed")), "typed");
}

TEST(WifiNetworkEdit, AnEmptyPostedPasswordIsAnOpenNetwork) {
  EXPECT_EQ(WifiNetworkEdit::password("Home", "stored", "Home", std::string()), "");
}

TEST(WifiNetworkEdit, WithNonePostedTheSameNetworkKeepsItsPassword) {
  EXPECT_EQ(WifiNetworkEdit::password("Home", "stored", "Home", std::nullopt), "stored");
}

TEST(WifiNetworkEdit, WithNonePostedARenamedNetworkGetsNone) {
  EXPECT_EQ(WifiNetworkEdit::password("Home", "stored", "Free Wi-Fi", std::nullopt), "");
  // An SSID is bytes: another case is another network.
  EXPECT_EQ(WifiNetworkEdit::password("Home", "stored", "home", std::nullopt), "");
}

}  // namespace
