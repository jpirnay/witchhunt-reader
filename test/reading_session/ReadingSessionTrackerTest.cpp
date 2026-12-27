// A session past midnight: each day keeps the reading done on it.
//
// The store files a session under the day it began, so an hour read from 23:30 went to the day before, and the streak
// lost the day it was read on. CrossInk e7760b58 (Julia Nguyen) keeps dated arrays for this; here the session is cut in
// two at the first page turn of the new day.
//
// A sitting shorter than the Minimum Session Time is no session (#1084): the book the device reopens at boot and is
// left a few seconds later leaves no trace. One page counts at most the Idle Time Threshold (#84).
#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "Arduino.h"
#include "FailedSaves.h"
#include "HalClock.h"
#include "ReadingSessionTracker.h"
#include "ReadingStats.h"
#include "ReadingStatsLimits.h"

namespace {

struct Session {
  std::string docId;
  uint32_t seconds;
  uint32_t pages;
  uint8_t progress;
  time_t walltime;
};
std::vector<Session> g_sessions;
ReadingStatsStore::WriteResult g_result = ReadingStatsStore::WriteResult::Done;

time_t g_now = 0;
bool g_synced = true;
ReadingSessionTracker::Limits g_limits{};

constexpr time_t kDay = 86400;
constexpr time_t kDayStart = 20463 * kDay;  // any day: the stub store's days are UTC
constexpr time_t kBeforeMidnight = kDayStart + kDay - 120;
constexpr time_t kNoon = kDayStart + kDay / 2;

}  // namespace

namespace HalClock {
time_t now() { return g_now; }
bool isSynced() { return g_synced; }
}  // namespace HalClock

// The store as a recorder: what the tracker hands it is what the test reads. A day is 86400 s of the epoch.
ReadingStatsStore ReadingStatsStore::instance;
uint16_t localDayIndexFromEpoch(const time_t epoch) { return static_cast<uint16_t>(epoch / kDay); }
ReadingStatsStore::WriteResult ReadingStatsStore::recordSession(const std::string& docId, const std::string&,
                                                                const std::string&, const uint32_t seconds,
                                                                const uint32_t pages, const uint8_t progress,
                                                                const time_t walltime) {
  g_sessions.push_back({docId, seconds, pages, progress, walltime});
  return g_result;
}
ReadingStatsStore::WriteResult ReadingStatsStore::markFinished(const std::string&, const std::string&,
                                                               const std::string&, time_t) {
  return g_result;
}

// The firmware reads the settings (ReadingStatsLimits.cpp); the test sets them.
ReadingSessionTracker::Limits ReadingSessionTracker::limits() { return g_limits; }

namespace {

class Tracker : public ::testing::Test {
 protected:
  void SetUp() override {
    g_sessions.clear();
    g_result = ReadingStatsStore::WriteResult::Done;
    FailedSaves::take();
    host_clock::valueRef() = 1000;
    g_now = kBeforeMidnight;
    g_synced = true;
    g_limits = {ReadingStatsLimits::minSessionSeconds(ReadingStatsLimits::MIN_SESSION_DEFAULT),
                ReadingStatsLimits::idleTimeThresholdSeconds(ReadingStatsLimits::IDLE_TIME_THRESHOLD_DEFAULT)};
  }

  // Reading on for `seconds`, then a page turn.
  void readFor(const uint32_t seconds) {
    host_clock::valueRef() += seconds * 1000UL;
    g_now += seconds;
    tracker.onPageTurn();
  }

  ReadingSessionTracker tracker;
};

uint16_t dayOf(const Session& session) { return localDayIndexFromEpoch(session.walltime); }

}  // namespace

TEST_F(Tracker, ASessionWithinOneDayIsOneSession) {
  tracker.begin("doc", "T", "A");
  readFor(30);
  readFor(30);
  tracker.end();
  ASSERT_EQ(g_sessions.size(), 1u);
  EXPECT_EQ(g_sessions[0].seconds, 60u);
  EXPECT_EQ(g_sessions[0].pages, 2u);
}

TEST_F(Tracker, ReadingPastMidnightIsFiledUnderBothDays) {
  tracker.begin("doc", "T", "A");
  readFor(60);  // 23:59:00
  readFor(80);  // 00:00:20: the first turn of the new day
  readFor(40);
  readFor(40);
  tracker.end();
  ASSERT_EQ(g_sessions.size(), 2u);
  EXPECT_EQ(dayOf(g_sessions[0]), localDayIndexFromEpoch(kBeforeMidnight));
  EXPECT_EQ(dayOf(g_sessions[1]), localDayIndexFromEpoch(kBeforeMidnight) + 1);
  EXPECT_EQ(g_sessions[0].seconds, 140u);
  EXPECT_EQ(g_sessions[1].seconds, 80u);
}

TEST_F(Tracker, NoSecondAndNoPageIsLostAtTheCut) {
  tracker.begin("doc", "T", "A");
  readFor(60);
  readFor(80);
  readFor(40);
  tracker.end();
  ASSERT_EQ(g_sessions.size(), 2u);
  EXPECT_EQ(g_sessions[0].seconds + g_sessions[1].seconds, 180u);
  EXPECT_EQ(g_sessions[0].pages + g_sessions[1].pages, 3u);
}

TEST_F(Tracker, TheCutKeepsTheBookAndItsProgress) {
  tracker.begin("doc", "T", "A");
  tracker.updateProgress(42);
  readFor(150);
  EXPECT_TRUE(tracker.isActive());
  EXPECT_EQ(tracker.getDocId(), "doc");
  tracker.end();
  ASSERT_EQ(g_sessions.size(), 2u);
  EXPECT_EQ(g_sessions[0].progress, 42);
  EXPECT_EQ(g_sessions[1].progress, 42);
}

// The reader's "current session" card is one sitting, whichever days it is filed under.
// The session is recorded after the book was marked as read, and its progress is what the statistics keep.
TEST_F(Tracker, ABookMarkedAsReadIsRecordedAtOneHundredPercent) {
  tracker.begin("doc", "T", "A");
  tracker.updateProgress(42);
  readFor(60);
  tracker.markFinished();
  tracker.end();
  ASSERT_EQ(g_sessions.size(), 1u);
  EXPECT_EQ(g_sessions[0].progress, 100);
}

TEST_F(Tracker, ReadingOnInABookMarkedAsReadRecordsWhereItIs) {
  tracker.begin("doc", "T", "A");
  tracker.updateProgress(42);
  tracker.markFinished();
  tracker.updateProgress(43);
  readFor(60);
  tracker.end();
  ASSERT_EQ(g_sessions.size(), 1u);
  EXPECT_EQ(g_sessions[0].progress, 43);
}

// The session is gone with the book that is closed: nothing keeps it for another try.
TEST_F(Tracker, ASessionTheCardRefusedIsTold) {
  tracker.begin("doc", "T", "A");
  readFor(60);
  tracker.end();
  EXPECT_FALSE(FailedSaves::take());

  g_result = ReadingStatsStore::WriteResult::Failed;
  tracker.begin("doc", "T", "A");
  readFor(60);
  tracker.markFinished();
  EXPECT_TRUE(FailedSaves::take());
  tracker.end();
  EXPECT_TRUE(FailedSaves::take());
  EXPECT_FALSE(FailedSaves::take());

  // No memory for it is no error of the card's, which is all the message can say.
  g_result = ReadingStatsStore::WriteResult::NoMemory;
  tracker.begin("doc", "T", "A");
  readFor(60);
  tracker.end();
  EXPECT_FALSE(FailedSaves::take());
}

TEST_F(Tracker, TheLiveFiguresRunOnAcrossTheCut) {
  tracker.begin("doc", "T", "A");
  readFor(60);
  readFor(80);
  readFor(40);
  EXPECT_EQ(tracker.getLiveSeconds(), 180u);
  EXPECT_EQ(tracker.getLivePages(), 3u);
}

TEST_F(Tracker, WithoutAClockThereIsNoDayToCutAt) {
  g_synced = false;
  tracker.begin("doc", "T", "A");
  readFor(60);
  readFor(80);
  tracker.end();
  EXPECT_EQ(g_sessions.size(), 1u);
}

// A clock corrected backwards is not a new day of reading.
TEST_F(Tracker, AClockSetBackIsNoCut) {
  tracker.begin("doc", "T", "A");
  g_now -= 2 * kDay;
  readFor(60);
  tracker.end();
  EXPECT_EQ(g_sessions.size(), 1u);
}

// The minimum session time.

TEST_F(Tracker, ASittingShorterThanTheMinimumIsNoSession) {
  tracker.begin("doc", "T", "A");
  tracker.updateProgress(42);
  readFor(10);
  readFor(10);
  tracker.end();
  EXPECT_TRUE(g_sessions.empty()) << "time, pages, progress and day all stay out";
  EXPECT_FALSE(tracker.isActive());
}

TEST_F(Tracker, ASittingThatReachesTheMinimumIsASession) {
  tracker.begin("doc", "T", "A");
  readFor(10);
  readFor(10);
  readFor(10);
  tracker.end();
  ASSERT_EQ(g_sessions.size(), 1u);
  EXPECT_EQ(g_sessions[0].seconds, 30u);
  EXPECT_EQ(g_sessions[0].pages, 3u);
}

// The time after the last page turn is reading too: a sitting that reaches the minimum on its last page counts.
TEST_F(Tracker, TheTimeOnTheLastPageCountsTowardTheMinimum) {
  tracker.begin("doc", "T", "A");
  readFor(20);
  host_clock::valueRef() += 15 * 1000UL;
  tracker.end();
  ASSERT_EQ(g_sessions.size(), 1u);
  EXPECT_EQ(g_sessions[0].seconds, 35u);
}

TEST_F(Tracker, WithTheMinimumOffEverySittingIsASession) {
  g_limits.minSessionSeconds = 0;
  tracker.begin("doc", "T", "A");
  readFor(5);
  tracker.end();
  ASSERT_EQ(g_sessions.size(), 1u);
  EXPECT_EQ(g_sessions[0].seconds, 5u);
}

// The next sitting starts from nothing: what a short one read is not carried into it.
TEST_F(Tracker, AShortSittingLeavesNothingForTheNext) {
  tracker.begin("doc", "T", "A");
  readFor(20);
  tracker.end();
  tracker.begin("doc", "T", "A");
  readFor(20);
  tracker.end();
  EXPECT_TRUE(g_sessions.empty());
}

// A sitting still under the minimum at midnight is no reading of the day before: it moves to the new day whole.
TEST_F(Tracker, AShortStretchBeforeMidnightJoinsTheNewDay) {
  g_now = kDayStart + kDay - 10;  // 23:59:50
  tracker.begin("doc", "T", "A");
  readFor(15);  // 00:00:05, 15 s read: under the minimum, no cut
  readFor(30);
  tracker.end();
  ASSERT_EQ(g_sessions.size(), 1u);
  EXPECT_EQ(dayOf(g_sessions[0]), localDayIndexFromEpoch(kDayStart) + 1);
  EXPECT_EQ(g_sessions[0].seconds, 45u);
  EXPECT_EQ(g_sessions[0].pages, 2u);
}

TEST_F(Tracker, AShortStretchBeforeMidnightThatGoesNoFurtherIsNoSession) {
  g_now = kDayStart + kDay - 10;
  tracker.begin("doc", "T", "A");
  readFor(15);
  tracker.end();
  EXPECT_TRUE(g_sessions.empty());
}

// Past the minimum before midnight, the sitting is a session: what it reads after midnight counts however short.
TEST_F(Tracker, AfterTheCutTheNewDaysPartCountsHoweverShort) {
  tracker.begin("doc", "T", "A");
  readFor(60);  // 23:59:00
  readFor(80);  // 00:00:20: the cut
  readFor(5);
  tracker.end();
  ASSERT_EQ(g_sessions.size(), 2u);
  EXPECT_EQ(g_sessions[0].seconds, 140u);
  EXPECT_EQ(g_sessions[1].seconds, 5u);
  EXPECT_EQ(dayOf(g_sessions[1]), localDayIndexFromEpoch(kBeforeMidnight) + 1);
}

// The idle time threshold: the most one page counts. Past it the book is lying open, not being read.

TEST_F(Tracker, APageCountsAtMostTheIdleTimeThreshold) {
  g_now = kNoon;
  tracker.begin("doc", "T", "A");
  readFor(60);
  readFor(240);  // four minutes on one page: the default counts 90 s of it
  tracker.end();
  ASSERT_EQ(g_sessions.size(), 1u);
  EXPECT_EQ(g_sessions[0].seconds, 150u);
  EXPECT_EQ(g_sessions[0].pages, 2u) << "the page still turned";
}

TEST_F(Tracker, TheIdleTimeThresholdFollowsTheSetting) {
  g_limits.idleTimeThresholdSeconds = 300;
  g_now = kNoon;
  tracker.begin("doc", "T", "A");
  readFor(240);
  readFor(400);
  tracker.end();
  ASSERT_EQ(g_sessions.size(), 1u);
  EXPECT_EQ(g_sessions[0].seconds, 540u) << "240 s whole, then 300 of the 400";
}

// The book left open until it goes to sleep: the last page is held to the threshold too.
TEST_F(Tracker, TheLastPageIsHeldToTheIdleTimeThreshold) {
  g_limits.idleTimeThresholdSeconds = 60;
  tracker.begin("doc", "T", "A");
  readFor(30);
  host_clock::valueRef() += 600 * 1000UL;
  tracker.end();
  ASSERT_EQ(g_sessions.size(), 1u);
  EXPECT_EQ(g_sessions[0].seconds, 90u);
}
