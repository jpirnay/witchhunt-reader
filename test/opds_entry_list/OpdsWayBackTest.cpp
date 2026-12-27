// The addresses of the catalog pages left on the way to the one on screen, on the card.
#include <gtest/gtest.h>

#include <string>

#include "HalStorage.h"
#include "util/OpdsScratch.h"
#include "util/OpdsWayBack.h"

namespace {

std::string page(const int number) { return "http://books.example/opds?page=" + std::to_string(number); }

class OpdsWayBackTest : public testing::Test {
 protected:
  void SetUp() override { Storage.reset(); }
  void TearDown() override { Storage.reset(); }
};

}  // namespace

TEST_F(OpdsWayBackTest, GivesThePagesBackLastOneFirst) {
  OpdsWayBack way;
  EXPECT_TRUE(way.empty());
  // The catalog's own first page has no address.
  ASSERT_TRUE(way.push(""));
  EXPECT_FALSE(way.empty());
  ASSERT_TRUE(way.push(page(1)));
  ASSERT_TRUE(way.push(page(2)));

  std::string address;
  ASSERT_TRUE(way.pop(address));
  EXPECT_EQ(address, page(2));
  ASSERT_TRUE(way.pop(address));
  EXPECT_EQ(address, page(1));
  ASSERT_TRUE(way.pop(address));
  EXPECT_EQ(address, "");
  EXPECT_TRUE(way.empty());
}

TEST_F(OpdsWayBackTest, AStepAfterAStepBackTakesItsPlace) {
  OpdsWayBack way;
  ASSERT_TRUE(way.push(""));
  ASSERT_TRUE(way.push("http://books.example/a-long-address-that-is-left-again"));
  std::string address;
  ASSERT_TRUE(way.pop(address));
  ASSERT_TRUE(way.push("http://books.example/b"));

  ASSERT_TRUE(way.pop(address));
  EXPECT_EQ(address, "http://books.example/b");
  ASSERT_TRUE(way.pop(address));
  EXPECT_EQ(address, "");
  EXPECT_TRUE(way.empty());
}

// "Next page" is a step too.
TEST_F(OpdsWayBackTest, HasNoLongestWay) {
  OpdsWayBack way;
  for (int i = 0; i < 3000; i++) ASSERT_TRUE(way.push(page(i)));
  std::string address;
  for (int i = 2999; i >= 0; i--) {
    ASSERT_TRUE(way.pop(address));
    ASSERT_EQ(address, page(i));
  }
  EXPECT_TRUE(way.empty());
}

// The page on screen stays where it is then, and so does its way back.
TEST_F(OpdsWayBackTest, AStepTheCardDoesNotTakeIsNone) {
  OpdsWayBack way;
  ASSERT_TRUE(way.push(page(1)));
  Storage.writeBudget = 10;
  EXPECT_FALSE(way.push(page(2)));
  Storage.writeBudget = -1;

  std::string address;
  ASSERT_TRUE(way.pop(address));
  EXPECT_EQ(address, page(1));
  EXPECT_TRUE(way.empty());
}

// Back must lead out of the catalog all the same.
TEST_F(OpdsWayBackTest, OneTheCardDoesNotGiveEndsTheWay) {
  OpdsWayBack way;
  ASSERT_TRUE(way.push(page(1)));
  ASSERT_TRUE(way.push(page(2)));
  Storage.failOpen.insert(HalStorage::key(OpdsScratch::kWayBack));
  std::string address = "as before";
  EXPECT_FALSE(way.pop(address));
  EXPECT_EQ(address, "");
  EXPECT_TRUE(way.empty());
}

TEST_F(OpdsWayBackTest, AFileThatIsNotItsOwnEndsTheWay) {
  OpdsWayBack way;
  ASSERT_TRUE(way.push(page(1)));
  std::string bytes = Storage.content(OpdsScratch::kWayBack);
  for (size_t i = bytes.size() - 4; i < bytes.size(); i++) bytes[i] = '\xff';
  Storage.put(OpdsScratch::kWayBack, bytes);
  std::string address;
  EXPECT_FALSE(way.pop(address));
  EXPECT_TRUE(way.empty());
}

TEST_F(OpdsWayBackTest, StartsAnew) {
  OpdsWayBack way;
  ASSERT_TRUE(way.push(page(1)));
  way.clear();
  EXPECT_TRUE(way.empty());
  ASSERT_TRUE(way.push(page(7)));
  std::string address;
  ASSERT_TRUE(way.pop(address));
  EXPECT_EQ(address, page(7));
  EXPECT_TRUE(way.empty());
}
