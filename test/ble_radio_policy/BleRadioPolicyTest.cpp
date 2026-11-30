// BleRadioPolicy: when the Bluetooth LE radio may start, when a start is rolled back, when a running radio stops.
#include <gtest/gtest.h>

#include "BleRadioPolicy.h"

namespace {

using BleRadioPolicy::afterStart;
using BleRadioPolicy::beforeStart;
using BleRadioPolicy::Heap;
using BleRadioPolicy::Keep;
using BleRadioPolicy::kIdleNoLinkMs;
using BleRadioPolicy::kS3MinimumLargest;
using BleRadioPolicy::kS3Profile;
using BleRadioPolicy::kS3StackBytes;
using BleRadioPolicy::Verdict;
using BleRadioPolicy::whileRunning;

constexpr size_t kNeeded = kS3StackBytes + kS3MinimumLargest;

TEST(BleRadioPolicy, TheMarginCoversEveryMeasuredStart) {
  // begin() at Home, internal RAM before minus after (CMD:STATE, 2026-11-28): X4 Pro, T5S3, Picco.
  for (const size_t measured : {180920u - 134312u, 126968u - 80320u, 176780u - 130212u}) {
    EXPECT_GE(kS3StackBytes, measured + 4096);
  }
}

TEST(BleRadioPolicy, AWholeHeapStarts) { EXPECT_EQ(beforeStart(Heap{kNeeded, kS3MinimumLargest}, false), Verdict::Ok); }

TEST(BleRadioPolicy, OneByteShortOfTheRadioAndItsRoomIsHeapLow) {
  EXPECT_EQ(beforeStart(Heap{kNeeded - 1, kNeeded - 1}, false), Verdict::HeapLow);
}

TEST(BleRadioPolicy, EnoughBytesWithNoWholeBlockIsHeapInPieces) {
  EXPECT_EQ(beforeStart(Heap{kNeeded + 100000, kS3MinimumLargest - 1}, false), Verdict::HeapInPieces);
}

TEST(BleRadioPolicy, UsbDriveKeepsTheRadioOffWhateverTheHeap) {
  EXPECT_EQ(beforeStart(Heap{1u << 20, 1u << 19}, true), Verdict::StorageBusy);
  EXPECT_EQ(afterStart(Heap{1u << 20, 1u << 19}, true), Verdict::StorageBusy);
}

TEST(BleRadioPolicy, TheMeasuredBoardsStartAtHome) {
  // Internal free / largest at Home with BLE linked, TinyUSB device-only build, before and after begin().
  struct Board {
    Heap before;
    Heap after;
  };
  const Board boards[] = {
      {{180920, 139252}, {134312, 94196}},  // X4 Pro
      {{126968, 81908}, {80320, 38900}},    // T5S3
      {{176780, 131060}, {130212, 90100}},  // Picco
  };
  for (const Board& b : boards) {
    EXPECT_EQ(beforeStart(b.before, false, kS3Profile), Verdict::Ok);
    EXPECT_EQ(afterStart(b.after, false, kS3Profile), Verdict::Ok);
  }
}

TEST(BleRadioPolicy, AStartThatLeavesNoWholeBlockIsRolledBack) {
  EXPECT_EQ(afterStart(Heap{60000, kS3MinimumLargest - 1}, false), Verdict::HeapInPieces);
  EXPECT_EQ(afterStart(Heap{60000, kS3MinimumLargest}, false), Verdict::Ok);
}

TEST(BleRadioPolicy, ALinkedRemoteIsNeverIdle) {
  EXPECT_EQ(whileRunning(/*linked=*/true, /*connecting=*/false, 10 * kIdleNoLinkMs, false), Keep::Keep);
}

TEST(BleRadioPolicy, AConnectInProgressIsNotIdle) {
  EXPECT_EQ(whileRunning(/*linked=*/false, /*connecting=*/true, 10 * kIdleNoLinkMs, false), Keep::Keep);
}

TEST(BleRadioPolicy, NothingLinkedStopsAtTheIdleTimeNotBefore) {
  EXPECT_EQ(whileRunning(false, false, kIdleNoLinkMs - 1, false), Keep::Keep);
  EXPECT_EQ(whileRunning(false, false, kIdleNoLinkMs, false), Keep::StopIdleNoLink);
}

TEST(BleRadioPolicy, TheIdleTimeCoversTheSdkReconnectWindow) {
  // BleKeyboardHost::armBondedReconnect() scans for 120 s after it is armed: a shorter idle stop would cut it off.
  EXPECT_GE(kIdleNoLinkMs, 120u * 1000u);
}

TEST(BleRadioPolicy, UsbDriveStopsARunningRadioEvenWithARemoteLinked) {
  EXPECT_EQ(whileRunning(/*linked=*/true, false, 0, /*storageBusy=*/true), Keep::StopStorage);
}

// --- On or off (decide) ---

using BleRadioPolicy::decide;
using BleRadioPolicy::Decision;
using BleRadioPolicy::Wish;

constexpr Wish kWanted{/*wanted=*/true,       /*wifiOn=*/false,      /*wifiForeground=*/false,
                       /*wifiYield=*/false,
                       /*storageBusy=*/false, /*idleLatched=*/false, /*retryDue=*/true};

TEST(BleRadioPolicy, AWantedRadioStarts) { EXPECT_EQ(decide(false, kWanted), Decision::Start); }

TEST(BleRadioPolicy, NothingStartsARadioNobodyWants) {
  Wish w = kWanted;
  w.wanted = false;
  EXPECT_EQ(decide(false, w), Decision::Keep);
}

TEST(BleRadioPolicy, SwitchingOffStopsARunningRadio) {
  Wish w = kWanted;
  w.wanted = false;
  EXPECT_EQ(decide(true, w), Decision::StopUnwanted);
}

TEST(BleRadioPolicy, AWifiScreenStopsTheRadioAndKeepsItOff) {
  Wish w = kWanted;
  w.wifiOn = true;
  w.wifiForeground = true;
  EXPECT_EQ(decide(true, w), Decision::StopWifi);
  EXPECT_EQ(decide(false, w), Decision::Keep);
  w.wifiOn = false;
  w.wifiForeground = false;
  EXPECT_EQ(decide(false, w), Decision::Start);
}

// File Transfer's network picker: the screen is open before its Wi-Fi comes up. A start there would be stopped on the
// next pass, and started again on the one after.
TEST(BleRadioPolicy, AWifiScreenWithItsWifiNotYetUpStartsNothing) {
  Wish w = kWanted;
  w.wifiForeground = true;
  EXPECT_EQ(decide(false, w), Decision::Keep);
  EXPECT_EQ(decide(true, w), Decision::StopWifi);
}

TEST(BleRadioPolicy, ABackgroundSyncRunsBesideTheRadio) {
  Wish w = kWanted;
  w.wifiOn = true;
  EXPECT_EQ(decide(true, w), Decision::Keep);
}

TEST(BleRadioPolicy, OnTheC3AnyWifiStopsTheRadio) {
  Wish w = kWanted;
  w.wifiOn = true;  // no Wi-Fi screen: Wi-Fi brought up some other way
  w.besideWifi = BleRadioPolicy::runsBesideWifi(/*pooled=*/true);
  EXPECT_EQ(decide(true, w), Decision::StopWifi);
  // And it stays off until Wi-Fi is gone.
  EXPECT_EQ(decide(false, w), Decision::Keep);
  w.wifiOn = false;
  EXPECT_EQ(decide(false, w), Decision::Start);
}

TEST(BleRadioPolicy, OnlyThePooledRadioStopsForBackgroundWifi) {
  EXPECT_TRUE(BleRadioPolicy::runsBesideWifi(/*pooled=*/false));
  EXPECT_FALSE(BleRadioPolicy::runsBesideWifi(/*pooled=*/true));
}

TEST(BleRadioPolicy, NoStartWhileWifiIsUp) {
  Wish w = kWanted;
  w.wifiOn = true;
  EXPECT_EQ(decide(false, w), Decision::Keep);
}

TEST(BleRadioPolicy, ARadioThatSteppedAsideWaitsForTheSessionToEnd) {
  Wish w = kWanted;
  w.wifiYield = true;  // the sync's Wi-Fi is not up yet, or the session is still running
  EXPECT_EQ(decide(false, w), Decision::Keep);
  w.wifiYield = false;
  EXPECT_EQ(decide(false, w), Decision::Start);
}

TEST(BleRadioPolicy, AnIdleStopHoldsUntilSomethingWakesIt) {
  Wish w = kWanted;
  w.idleLatched = true;
  EXPECT_EQ(decide(false, w), Decision::Keep);
  EXPECT_EQ(decide(true, w), Decision::Keep);  // a running radio's idle time is whileRunning()'s
}

TEST(BleRadioPolicy, ARefusedStartWaitsForItsRetry) {
  Wish w = kWanted;
  w.retryDue = false;
  EXPECT_EQ(decide(false, w), Decision::Keep);
}

TEST(BleRadioPolicy, UsbDriveKeepsAWantedRadioOff) {
  Wish w = kWanted;
  w.storageBusy = true;
  EXPECT_EQ(decide(false, w), Decision::Keep);
}

// --- The C3: the pool in the secondary framebuffer ---

using BleRadioPolicy::kC3Profile;
using BleRadioPolicy::kPoolSettleMs;
using BleRadioPolicy::poolReady;
using BleRadioPolicy::wantedHere;

TEST(BleRadioPolicy, TheX3StartsInABookAsItDidInTheSoak) {
  // E2/E3 on the X3: about 59.8 KB free and a 51 KB block in a book before the start.
  EXPECT_EQ(beforeStart(Heap{59768, 51188}, false, kC3Profile), Verdict::Ok);
  // During a session the reader kept about 39.7 KB free and a 36.9 KB block: the start is not rolled back.
  EXPECT_EQ(afterStart(Heap{39700, 36852}, false, kC3Profile), Verdict::Ok);
}

TEST(BleRadioPolicy, TheC3GateWaitsForTheRoomOutsideThePool) {
  EXPECT_EQ(beforeStart(Heap{kC3Profile.stackBytes + kC3Profile.minimumLargest - 1, 40000}, false, kC3Profile),
            Verdict::HeapLow);
  EXPECT_EQ(beforeStart(Heap{60000, kC3Profile.minimumLargest - 1}, false, kC3Profile), Verdict::HeapInPieces);
}

TEST(BleRadioPolicy, ThePooledRadioRunsInABookAndOnItsScreenOnly) {
  EXPECT_FALSE(wantedHere(/*pooled=*/true, /*inReader=*/false, /*screenOpen=*/false));
  EXPECT_TRUE(wantedHere(true, true, false));
  EXPECT_TRUE(wantedHere(true, false, true));
  // The S3 boards keep it wherever the user is.
  EXPECT_TRUE(wantedHere(false, false, false));
}

TEST(BleRadioPolicy, TheBlockIsTakenAgainOnceThePageIsOnThePanel) {
  // Home and the screen settled: at once, with no settle time.
  EXPECT_TRUE(poolReady(/*pooled=*/true, /*bufferHome=*/true, /*homeForMs=*/0, /*screenSettled=*/true));
  // A frame still on its way (the page after a build, its gray): the block waits.
  EXPECT_FALSE(poolReady(true, true, kPoolSettleMs - 1, false));
}

TEST(BleRadioPolicy, AScreenThatNeverSettlesGetsTheRadioAfterTheSettleTime) {
  EXPECT_TRUE(poolReady(true, true, kPoolSettleMs, false));
}

TEST(BleRadioPolicy, ABlockAwayIsNeverTakenWhateverTheScreenSays) {
  // A build holds it (Background-C's borrow), or it is lent elsewhere.
  EXPECT_FALSE(poolReady(true, false, 60000, true));
  EXPECT_FALSE(poolReady(true, false, 60000, false));
}

TEST(BleRadioPolicy, WithoutAPoolTheBlockIsNoCondition) { EXPECT_TRUE(poolReady(false, false, 0, false)); }

TEST(BleRadioPolicy, NoStartWhileThePoolIsNotReady) {
  Wish w = kWanted;
  w.poolReady = false;
  EXPECT_EQ(decide(false, w), Decision::Keep);
  // A radio that is up keeps running: its block is its own until something asks for it.
  EXPECT_EQ(decide(true, w), Decision::Keep);
}

}  // namespace
