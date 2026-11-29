// lib/hal/StandingLend.h: who holds a standing lend of the secondary framebuffer, and how it is asked back.
#include <StandingLend.h>
#include <gtest/gtest.h>

namespace {

// The holder's side, as HalDisplay sees it: its callback ends the lend (or keeps it, when its stop fails).
StandingLend* lend = nullptr;
int calls = 0;
bool givesBack = true;

void reclaimed() {
  ++calls;
  if (givesBack) lend->end();
}

void other() {}

class StandingLendTest : public ::testing::Test {
 protected:
  void SetUp() override {
    lend = &subject;
    calls = 0;
    givesBack = true;
  }
  StandingLend subject;
};

TEST_F(StandingLendTest, NothingHeldNeedsNoReclaim) {
  EXPECT_FALSE(subject.held());
  EXPECT_TRUE(subject.reclaim());
  EXPECT_EQ(calls, 0);
  EXPECT_FALSE(subject.end());
}

TEST_F(StandingLendTest, OneHolderAtATime) {
  EXPECT_FALSE(subject.begin(nullptr));
  ASSERT_TRUE(subject.begin(&reclaimed));
  EXPECT_TRUE(subject.held());
  EXPECT_FALSE(subject.begin(&other));
  EXPECT_FALSE(subject.begin(&reclaimed));
}

TEST_F(StandingLendTest, ReclaimAsksTheHolderOnce) {
  ASSERT_TRUE(subject.begin(&reclaimed));
  EXPECT_TRUE(subject.reclaim());
  EXPECT_EQ(calls, 1);
  EXPECT_FALSE(subject.held());
  // Nothing stands any more: a second ask does not reach the old holder.
  EXPECT_TRUE(subject.reclaim());
  EXPECT_EQ(calls, 1);
}

TEST_F(StandingLendTest, AHolderThatKeepsTheBlockFailsTheReclaim) {
  givesBack = false;
  ASSERT_TRUE(subject.begin(&reclaimed));
  EXPECT_FALSE(subject.reclaim());
  EXPECT_TRUE(subject.held());
  // It is asked again next time, and gives it back then.
  givesBack = true;
  EXPECT_TRUE(subject.reclaim());
  EXPECT_EQ(calls, 2);
}

TEST_F(StandingLendTest, TheHolderMayEndOnItsOwn) {
  ASSERT_TRUE(subject.begin(&reclaimed));
  EXPECT_TRUE(subject.end());
  EXPECT_FALSE(subject.held());
  EXPECT_TRUE(subject.reclaim());
  EXPECT_EQ(calls, 0);
  // And lend again afterwards.
  EXPECT_TRUE(subject.begin(&other));
}

}  // namespace
