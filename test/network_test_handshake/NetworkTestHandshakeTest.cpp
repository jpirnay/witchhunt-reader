#include <gtest/gtest.h>

#include <string>

#include "src/util/NetworkTestHandshake.h"

namespace {

using network_test::answers;
using network_test::keyFrom;
using network_test::turnsOff;

TEST(NetworkTestHandshake, TakesTheFirstLineAsTheKey) {
  EXPECT_EQ(keyFrom("0123456789abcdef"), "0123456789abcdef");
  EXPECT_EQ(keyFrom("  0123456789abcdef \r\nmore"), "0123456789abcdef");
  EXPECT_EQ(keyFrom(std::string(64, 'k')), std::string(64, 'k'));
}

TEST(NetworkTestHandshake, RefusesWhatIsNoKey) {
  EXPECT_EQ(keyFrom(""), "");
  EXPECT_EQ(keyFrom("0123456789abcde"), "");
  EXPECT_EQ(keyFrom(std::string(65, 'k')), "");
  EXPECT_EQ(keyFrom("0123456789 abcdef"), "");
  EXPECT_EQ(keyFrom("0123456789abcdef\xc3\xa4"), "");
  EXPECT_EQ(keyFrom("\n0123456789abcdef"), "");
}

TEST(NetworkTestHandshake, OffClosesThePort) {
  EXPECT_TRUE(turnsOff("off"));
  EXPECT_TRUE(turnsOff("off\n"));
  EXPECT_FALSE(turnsOff("offspring-of-a-long-key"));
  EXPECT_FALSE(turnsOff(""));
}

TEST(NetworkTestHandshake, OnlyTheWholeRightAnswerCounts) {
  const uint8_t mac[] = {0x00, 0x1f, 0xa5, 0xff};
  EXPECT_TRUE(answers("AUTH:001fa5ff", mac, sizeof(mac)));
  EXPECT_FALSE(answers("AUTH:001fa5fe", mac, sizeof(mac)));
  EXPECT_FALSE(answers("AUTH:101fa5ff", mac, sizeof(mac)));
  EXPECT_FALSE(answers("AUTH:001FA5FF", mac, sizeof(mac)));
  EXPECT_FALSE(answers("AUTH:001fa5f", mac, sizeof(mac)));
  EXPECT_FALSE(answers("AUTH:001fa5ff0", mac, sizeof(mac)));
  EXPECT_FALSE(answers("auth:001fa5ff", mac, sizeof(mac)));
  EXPECT_FALSE(answers("", mac, sizeof(mac)));
}

}  // namespace
