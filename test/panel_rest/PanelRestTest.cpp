// When the X3 gets its one full sync after heavy use (src/PanelRest.h).

#include <gtest/gtest.h>

#include "PanelRest.h"

namespace {

constexpr uint32_t kMinute = 60UL * 1000UL;

// `count` refreshes a second apart, from `nowMs` on. Returns the time of the last one.
uint32_t use(PanelRest& rest, uint32_t& refreshes, const uint32_t count, uint32_t nowMs) {
  for (uint32_t i = 0; i < count; i++) {
    nowMs += 1000;
    rest.note(++refreshes, nowMs);
  }
  return nowMs;
}

}  // namespace

TEST(PanelRest, NothingIsDueOnAFreshBoot) {
  PanelRest rest;
  EXPECT_FALSE(rest.due(0));
  EXPECT_FALSE(rest.due(PanelRest::kRestMs * 2));
}

TEST(PanelRest, DueOnceTheRestAfterHeavyUseIsLongEnough) {
  PanelRest rest;
  uint32_t refreshes = 0;
  const uint32_t last = use(rest, refreshes, PanelRest::kHeavyRefreshes, 0);
  EXPECT_FALSE(rest.due(last));
  EXPECT_FALSE(rest.due(last + PanelRest::kRestMs - 1));
  EXPECT_TRUE(rest.due(last + PanelRest::kRestMs));
}

TEST(PanelRest, LightUseIsNeverDue) {
  PanelRest rest;
  uint32_t refreshes = 0;
  const uint32_t last = use(rest, refreshes, PanelRest::kHeavyRefreshes - 1, 0);
  EXPECT_FALSE(rest.due(last + PanelRest::kRestMs));
  EXPECT_FALSE(rest.due(last + PanelRest::kRestMs * 10));
}

// The clock's frames are not in the count GfxRenderer keeps, so an idle Home passes the same number every time.
TEST(PanelRest, AnUnchangedCountDoesNotDisturbTheRest) {
  PanelRest rest;
  uint32_t refreshes = 0;
  const uint32_t last = use(rest, refreshes, PanelRest::kHeavyRefreshes, 0);
  for (uint32_t t = last; t < last + PanelRest::kRestMs; t += kMinute) rest.note(refreshes, t);
  EXPECT_TRUE(rest.due(last + PanelRest::kRestMs));
}

TEST(PanelRest, ARefreshStartsTheRestAnew) {
  PanelRest rest;
  uint32_t refreshes = 0;
  uint32_t last = use(rest, refreshes, PanelRest::kHeavyRefreshes, 0);
  last += 10 * kMinute;
  rest.note(++refreshes, last);
  EXPECT_FALSE(rest.due(last + 10 * kMinute));
  EXPECT_TRUE(rest.due(last + PanelRest::kRestMs));
}

// Pauses shorter than the rest do not end the use: a slow reader's turns add up.
TEST(PanelRest, UseAddsUpOverShortPauses) {
  PanelRest rest;
  uint32_t refreshes = 0;
  uint32_t now = 0;
  for (uint32_t i = 0; i < PanelRest::kHeavyRefreshes; i++) {
    now += 14 * kMinute;
    rest.note(++refreshes, now);
  }
  EXPECT_TRUE(rest.due(now + PanelRest::kRestMs));
}

TEST(PanelRest, AFullRestAfterLightUseStartsTheCountAnew) {
  PanelRest rest;
  uint32_t refreshes = 0;
  uint32_t last = use(rest, refreshes, PanelRest::kHeavyRefreshes - 1, 0);
  last = use(rest, refreshes, PanelRest::kHeavyRefreshes - 1, last + PanelRest::kRestMs);
  EXPECT_FALSE(rest.due(last + PanelRest::kRestMs));
  // One more, and this stretch alone is heavy.
  rest.note(++refreshes, last + 1000);
  EXPECT_TRUE(rest.due(last + 1000 + PanelRest::kRestMs));
}

// The full sync is a refresh itself: neither it nor the idle hours after it make another one due.
TEST(PanelRest, OncePerHeavyUse) {
  PanelRest rest;
  uint32_t refreshes = 0;
  const uint32_t last = use(rest, refreshes, PanelRest::kHeavyRefreshes, 0);
  const uint32_t due = last + PanelRest::kRestMs;
  ASSERT_TRUE(rest.due(due));
  rest.restart();
  EXPECT_FALSE(rest.due(due));  // the frame it asked for may not have shipped yet
  rest.note(++refreshes, due + 500);
  EXPECT_FALSE(rest.due(due + 500 + PanelRest::kRestMs));
  EXPECT_FALSE(rest.due(due + 500 + PanelRest::kRestMs * 20));
  // Heavy use again, and it is due again.
  const uint32_t again = use(rest, refreshes, PanelRest::kHeavyRefreshes, due + 500 + PanelRest::kRestMs * 20);
  EXPECT_TRUE(rest.due(again + PanelRest::kRestMs));
}

// millis() wraps after 49.7 days, which a reader that never sleeps reaches.
TEST(PanelRest, SurvivesTheWrapOfMillis) {
  PanelRest rest;
  uint32_t refreshes = 0;
  const uint32_t start = UINT32_MAX - 5 * kMinute;
  rest.note(++refreshes, start);
  const uint32_t last = use(rest, refreshes, PanelRest::kHeavyRefreshes, start);
  EXPECT_FALSE(rest.due(last + 14 * kMinute));
  EXPECT_TRUE(rest.due(last + PanelRest::kRestMs));
}
