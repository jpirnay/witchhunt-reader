// FreeType's fixed-point helpers, to the bit. The expected scales are what FreeType 2.13 itself reports for
// the bundled fonts at 150 dpi (14 pt Source Serif 4 Caption: x_scale 122356; 14 pt Inter: 59744).
#include <gtest/gtest.h>

#include <cstdint>

#include "TtfFixed.h"

using namespace ttf;

TEST(TtfFixed, MulFixRoundsHalfAwayFromZero) {
  EXPECT_EQ(5, mulFix(5, 0x10000));
  EXPECT_EQ(1, mulFix(1, 0x8000));    // 0.5
  EXPECT_EQ(-1, mulFix(-1, 0x8000));  // -0.5
  EXPECT_EQ(0, mulFix(1, 0x7FFF));
  EXPECT_EQ(-2, mulFix(3, -0x8000));  // -1.5
  EXPECT_EQ(1973, mulFix(1057, 122356));
  EXPECT_EQ(-487, mulFix(-261, 122356));
}

TEST(TtfFixed, MulFixWideKeepsTheHighBits) {
  EXPECT_EQ(int64_t{1} << 34, mulFixWide(1 << 24, 1 << 26));
  EXPECT_EQ(-(int64_t{1} << 34), mulFixWide(-(1 << 24), 1 << 26));
}

TEST(TtfFixed, DivFixGivesFreeTypesScales) {
  EXPECT_EQ(122356, divFix(1867, 1000));  // 14 pt, 1000 units per em
  EXPECT_EQ(104858, divFix(1600, 1000));  // 12 pt
  EXPECT_EQ(59744, divFix(1867, 2048));   // 14 pt, 2048 units per em
  EXPECT_EQ(76800, divFix(2400, 2048));   // 18 pt
  EXPECT_EQ(-122356, divFix(-1867, 1000));
  EXPECT_EQ(0x7FFFFFFF, divFix(1, 0));
}

TEST(TtfFixed, MulDivRoundsHalfAwayFromZero) {
  EXPECT_EQ(955906, mulDiv(500, 122356, 64));  // a 500-unit advance at 14 pt, in 16.16
  EXPECT_EQ(-955906, mulDiv(-500, 122356, 64));
  EXPECT_EQ(2, mulDiv(3, 1, 2));  // 1.5
  EXPECT_EQ(0x7FFFFFFF, mulDiv(1, 1, 0));
}

TEST(TtfFixed, MulDivIsTheSameEitherSideOfThirtyTwoBits) {
  // A dividend of 32 bits takes a 32-bit division: a * b + c / 2 on both sides of 2^32, against the quotient by its
  // definition.
  const int32_t as[] = {1, 3, 46341, 65535, 65536, 92681, 131071, 2147483647};
  const int32_t cs[] = {1, 2, 3, 4097, 65536, 100001, 2147483647};
  uint32_t small = 0;
  uint32_t large = 0;
  for (const int32_t a : as) {
    for (const int32_t c : cs) {
      for (int step = -3; step <= 3; ++step) {
        // b so that the dividend lies `step` times a from 2^32.
        const int64_t b = ((int64_t{1} << 32) - c / 2) / a + step;
        if (b < 0 || b > INT32_MAX) continue;
        const uint64_t dividend = static_cast<uint64_t>(a) * static_cast<uint64_t>(b) + static_cast<uint32_t>(c) / 2;
        (dividend >> 32 ? large : small)++;
        const uint64_t quotient = mulDivWide(a, static_cast<int32_t>(b), c);
        ASSERT_LE(quotient * static_cast<uint32_t>(c), dividend) << a << " * " << b << " / " << c;
        ASSERT_GT((quotient + 1) * static_cast<uint32_t>(c), dividend) << a << " * " << b << " / " << c;
        ASSERT_EQ(-static_cast<int64_t>(quotient), mulDivWide(a, static_cast<int32_t>(-b), c));
      }
    }
  }
  EXPECT_GT(small, 50u);
  EXPECT_GT(large, 50u);
}
