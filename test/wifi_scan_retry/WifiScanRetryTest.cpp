// Whether a scan's answer is believed or the scan asked for again (src/network/WifiScanRetry.h): a refusal and a scan
// that heard nothing are not believed at once, and both come to an end.
#include <gtest/gtest.h>

#include "network/WifiScanRetry.h"

using wifi_join::SCAN_FAILED;
using wifi_join::ScanRetry;

namespace {

constexpr unsigned long kAtOnce = 20;       // a refused scan
constexpr unsigned long kFullScan = 2200;   // one that listened on every channel
constexpr unsigned long kTimedOut = 60010;  // one the core gave up

}  // namespace

TEST(WifiScanRetry, NetworksHeardAreBelieved) {
  ScanRetry retry;
  EXPECT_FALSE(retry.askAgain(1, kFullScan));
  EXPECT_FALSE(retry.askAgain(24, kFullScan));
}

TEST(WifiScanRetry, ARefusedScanIsAskedForTwiceMore) {
  ScanRetry retry;
  EXPECT_TRUE(retry.askAgain(SCAN_FAILED, kAtOnce));
  EXPECT_TRUE(retry.askAgain(SCAN_FAILED, kAtOnce));
  EXPECT_FALSE(retry.askAgain(SCAN_FAILED, kAtOnce));
}

TEST(WifiScanRetry, AScanThatHeardNothingIsAskedForOnceMore) {
  ScanRetry retry;
  EXPECT_TRUE(retry.askAgain(0, kFullScan));
  EXPECT_FALSE(retry.askAgain(0, kFullScan));
}

TEST(WifiScanRetry, AScanTheCoreTimedOutIsNotRepeated) {
  ScanRetry retry;
  EXPECT_FALSE(retry.askAgain(SCAN_FAILED, kTimedOut));
}

// The repeat after a silent scan can be refused, and the one after a refusal can hear nothing.
TEST(WifiScanRetry, TheTwoAreCountedApart) {
  ScanRetry retry;
  EXPECT_TRUE(retry.askAgain(0, kFullScan));
  EXPECT_TRUE(retry.askAgain(SCAN_FAILED, kAtOnce));
  EXPECT_TRUE(retry.askAgain(SCAN_FAILED, kAtOnce));
  EXPECT_FALSE(retry.askAgain(0, kFullScan));
  EXPECT_FALSE(retry.askAgain(SCAN_FAILED, kAtOnce));
}
