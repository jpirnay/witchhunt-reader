#include <gtest/gtest.h>

#include <deque>
#include <random>
#include <string>

#include "lib/Logging/LogSpool.h"

namespace {

template <size_t N>
std::string drain(LogSpool<N>& spool, const size_t step) {
  std::string out;
  char buf[64];
  while (const size_t len = spool.take(buf, step)) out.append(buf, len);
  return out;
}

template <size_t N>
bool push(LogSpool<N>& spool, const std::string& line) {
  return spool.push(line.c_str(), line.size());
}

TEST(LogSpool, GivesLinesBackInOrder) {
  LogSpool<64> spool;
  EXPECT_TRUE(push(spool, "one\n"));
  EXPECT_TRUE(push(spool, "two\n"));
  EXPECT_EQ(spool.size(), 8u);
  EXPECT_EQ(drain(spool, 3), "one\ntwo\n");
  EXPECT_EQ(spool.size(), 0u);
}

TEST(LogSpool, FillsToTheLastByteAndNoFurther) {
  LogSpool<16> spool;
  EXPECT_TRUE(push(spool, "0123456789abcde\n"));
  EXPECT_FALSE(push(spool, "x"));
  EXPECT_EQ(drain(spool, 16), "0123456789abcde\n");
}

TEST(LogSpool, SaysHowManyLinesAreMissingAndWhere) {
  LogSpool<64> spool;
  const std::string sixty(59, 'a');
  EXPECT_TRUE(push(spool, sixty + "\n"));
  EXPECT_FALSE(push(spool, "lost 1\n"));
  EXPECT_FALSE(push(spool, "lost 2\n"));
  EXPECT_EQ(drain(spool, 64), sixty + "\n");
  EXPECT_TRUE(push(spool, "next\n"));
  EXPECT_TRUE(push(spool, "after\n"));
  EXPECT_EQ(drain(spool, 7), "-- 2 lines lost --\nnext\nafter\n");
}

TEST(LogSpool, ALineTooLongForItIsLostNotCut) {
  LogSpool<16> spool;
  EXPECT_FALSE(push(spool, std::string(17, 'a')));
  EXPECT_EQ(spool.size(), 0u);
}

// Against a plain queue of characters, over many wraps.
TEST(LogSpool, MatchesAQueueOverManyWraps) {
  LogSpool<61> spool;
  std::mt19937 rng(7);
  std::string expected;
  std::string got;
  unsigned lost = 0;
  size_t waiting = 0;
  for (int i = 0; i < 20000; ++i) {
    const std::string line = std::string(rng() % 20, static_cast<char>('a' + i % 26)) + "\n";
    const std::string note = lost ? "-- " + std::to_string(lost) + " lines lost --\n" : "";
    const bool fits = waiting + note.size() + line.size() <= 61;
    ASSERT_EQ(push(spool, line), fits) << i;
    if (fits) {
      expected += note + line;
      waiting += note.size() + line.size();
      lost = 0;
    } else {
      ++lost;
    }
    ASSERT_EQ(spool.size(), waiting);
    if (rng() % 3 == 0) {
      char buf[64];
      const size_t len = spool.take(buf, 1 + rng() % 60);
      got.append(buf, len);
      waiting -= len;
    }
  }
  got += drain(spool, 5);
  EXPECT_EQ(got, expected);
}

}  // namespace
