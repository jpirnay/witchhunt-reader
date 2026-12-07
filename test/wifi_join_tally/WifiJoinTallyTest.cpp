// The count of a Wi-Fi join's "network not found" reports (src/network/WifiJoinTally.h): a join gives up at the third
// report in a row; the AP answering anything resets the count, the station's own leave does not; a report for an
// earlier join never counts.
#include <gtest/gtest.h>

#include "network/WifiJoinTally.h"

using wifi_join::MissTally;

namespace {

constexpr uint8_t kNotFound = wifi_join::REASON_NO_AP_FOUND;

void reportTimes(MissTally& tally, uint32_t join, uint8_t reason, int times) {
  for (int i = 0; i < times; i++) tally.report(join, reason);
}

}  // namespace

TEST(WifiJoinTally, ReasonValuesAreTheStations) {
  EXPECT_EQ(wifi_join::REASON_ASSOC_LEAVE, 8);
  EXPECT_EQ(wifi_join::REASON_STA_LEAVING, 36);
  EXPECT_EQ(wifi_join::REASON_NO_AP_FOUND, 201);
  EXPECT_EQ(wifi_join::MISSING_AFTER_REPORTS, 3);
}

TEST(WifiJoinTally, NoReportNoVerdict) {
  MissTally tally;
  const uint32_t join = tally.begin();
  EXPECT_FALSE(tally.missing(join));
}

TEST(WifiJoinTally, ThirdReportGivesUp) {
  MissTally tally;
  const uint32_t join = tally.begin();
  reportTimes(tally, join, kNotFound, 2);
  EXPECT_FALSE(tally.missing(join));
  tally.report(join, kNotFound);
  EXPECT_TRUE(tally.missing(join));
}

// Every report on the X3 is followed by reason 36 a millisecond later; a deliberate disconnect sends 8.
TEST(WifiJoinTally, LeavingReasonsKeepTheCount) {
  MissTally tally;
  const uint32_t join = tally.begin();
  tally.report(join, kNotFound);
  tally.report(join, wifi_join::REASON_STA_LEAVING);
  tally.report(join, kNotFound);
  tally.report(join, wifi_join::REASON_ASSOC_LEAVE);
  tally.report(join, kNotFound);
  EXPECT_TRUE(tally.missing(join));
}

// A present network the sweeps missed twice, then a sweep that found the AP (a failed key exchange here): the network
// is there, so the count starts over.
TEST(WifiJoinTally, TwoMissesThenAnAnswerStartsOver) {
  MissTally tally;
  const uint32_t join = tally.begin();
  reportTimes(tally, join, kNotFound, 2);
  tally.report(join, 15);  // 4-way handshake timeout
  reportTimes(tally, join, kNotFound, 2);
  EXPECT_FALSE(tally.missing(join));
  tally.report(join, kNotFound);
  EXPECT_TRUE(tally.missing(join));
}

// Beacon timeout, no AP with compatible security, auth and association failures, handshake timeout: not "missing".
TEST(WifiJoinTally, OtherReasonsNeverCount) {
  MissTally tally;
  const uint32_t join = tally.begin();
  for (const uint8_t reason : {200, 202, 203, 204, 2, 210, 211}) reportTimes(tally, join, reason, 3);
  EXPECT_FALSE(tally.missing(join));
}

// A handler left from an earlier join (its removal raced the event task) reports with that join's number.
TEST(WifiJoinTally, AReportForAnEarlierJoinIsIgnored) {
  MissTally tally;
  const uint32_t earlier = tally.begin();
  const uint32_t later = tally.begin();
  reportTimes(tally, earlier, kNotFound, 3);
  EXPECT_FALSE(tally.missing(later));
  EXPECT_FALSE(tally.missing(earlier));
}

TEST(WifiJoinTally, ANewJoinStartsAtZero) {
  MissTally tally;
  const uint32_t first = tally.begin();
  reportTimes(tally, first, kNotFound, 3);
  ASSERT_TRUE(tally.missing(first));
  const uint32_t second = tally.begin();
  EXPECT_FALSE(tally.missing(second));
  reportTimes(tally, second, kNotFound, 2);
  EXPECT_FALSE(tally.missing(second));
}

TEST(WifiJoinTally, JoinZeroIsNoJoin) {
  MissTally tally;
  reportTimes(tally, 0, kNotFound, 3);
  EXPECT_FALSE(tally.missing(0));
  for (int i = 0; i < 5; i++) EXPECT_NE(tally.begin(), 0u);
}

// The sleep join reads the verdict again for its log line after the loop that ended on it.
TEST(WifiJoinTally, AnsweredAfterTheReportsStop) {
  MissTally tally;
  const uint32_t join = tally.begin();
  reportTimes(tally, join, kNotFound, 3);
  EXPECT_TRUE(tally.missing(join));
  EXPECT_TRUE(tally.missing(join));
  reportTimes(tally, join, kNotFound, 300);  // the count saturates instead of wrapping to 0
  EXPECT_TRUE(tally.missing(join));
}
