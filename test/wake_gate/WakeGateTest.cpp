// WakeGate: the boot wake gate's press classification, sampled at fixed times. FreshPress: which press is new.
#include <gtest/gtest.h>

#include <algorithm>
#include <vector>

#include "WakeGate.h"

namespace {

using G = WakeGate::Gestures;
using V = WakeGate::Verdict;
constexpr G kLongOnly{};  // the default: long hold only
constexpr G kShort{true, false, true};
constexpr G kDouble{false, true, true};

// Samples every POLL_INTERVAL_MS from `from` to `to`, inclusive; true if any sample decided.
bool feed(WakeGate& g, const bool pressed, const unsigned long from, const unsigned long to) {
  bool decided = false;
  for (unsigned long t = from; t <= to; t += WakeGate::POLL_INTERVAL_MS) decided = g.sample(pressed, t) || decided;
  return decided;
}

TEST(WakeGate, ReleasedAtTheFirstSampleIsNotPressed) {
  WakeGate g(kLongOnly, 300);
  EXPECT_TRUE(g.sample(false, 20));
  EXPECT_TRUE(g.decided());
  EXPECT_EQ(g.verdict(), V::NotPressed);
  EXPECT_EQ(g.decidedAtMs(), 20u);
  EXPECT_EQ(g.heldMs(), 0u);
}

TEST(WakeGate, ShortPressAcceptsAnyPressAtOnce) {
  WakeGate g(kShort, 300);
  EXPECT_TRUE(g.sample(true, 20));
  EXPECT_EQ(g.verdict(), V::ShortPress);
}

// A wake the power key caused (the gate's wokeOnPress): a quick tap is over before the first sample.
TEST(WakeGate, ATapOverBeforeTheFirstSampleWakesWhereATapIsTheGesture) {
  WakeGate g(kShort, 400, 0, 0, true);
  EXPECT_TRUE(g.sample(false, 60));
  EXPECT_EQ(g.verdict(), V::ShortPress);
  EXPECT_EQ(g.decidedAtMs(), 60u);

  // With no press behind the boot (a reset, a restart) a released pin stays "not pressed", whatever the gesture.
  WakeGate reset(kShort, 400);
  EXPECT_TRUE(reset.sample(false, 60));
  EXPECT_EQ(reset.verdict(), V::NotPressed);
}

TEST(WakeGate, ATapOverBeforeTheFirstSampleIsRefusedAtOnceWhereOnlyAHoldWakes) {
  WakeGate g(kLongOnly, 400, 0, 0, true);
  EXPECT_TRUE(g.sample(false, 60));
  EXPECT_EQ(g.verdict(), V::NotPressed);
}

TEST(WakeGate, ATapOverBeforeTheFirstSampleIsTheFirstClickOfADouble) {
  WakeGate g(kDouble, 400, 0, 0, true);
  EXPECT_FALSE(feed(g, false, 60, 150));
  EXPECT_TRUE(g.sample(true, 160));
  EXPECT_EQ(g.verdict(), V::DoubleClick);

  WakeGate single(kDouble, 400, 0, 0, true);
  EXPECT_FALSE(feed(single, false, 60, 350));
  EXPECT_TRUE(single.sample(false, 360));
  EXPECT_EQ(single.verdict(), V::NoSecondPress);

  WakeGate reset(kDouble, 400);
  EXPECT_TRUE(reset.sample(false, 60));
  EXPECT_EQ(reset.verdict(), V::NotPressed);
}

TEST(WakeGate, AHoldThatWokeTheChipIsStillTimed) {
  WakeGate g(kLongOnly, 400, 0, 0, true);
  EXPECT_FALSE(feed(g, true, 60, 390));
  EXPECT_TRUE(g.sample(true, 400));
  EXPECT_EQ(g.verdict(), V::LongHold);
}

TEST(WakeGate, LongHoldCountsFromTheAppsStart) {
  WakeGate g(kLongOnly, 300);
  EXPECT_FALSE(feed(g, true, 20, 290));
  EXPECT_TRUE(g.sample(true, 300));
  EXPECT_EQ(g.verdict(), V::LongHold);
  EXPECT_EQ(g.decidedAtMs(), 300u);
  EXPECT_EQ(g.heldMs(), 280u);
}

TEST(WakeGate, TheHoldBeforeTheAppCounts) {
  WakeGate g(kLongOnly, 400, 1000);
  EXPECT_TRUE(g.sample(true, 20));
  EXPECT_EQ(g.verdict(), V::LongHold);
}

TEST(WakeGate, ReleasedBeforeTheHoldIsRefusedAfterTheBounceTolerance) {
  WakeGate g(kLongOnly, 300);
  EXPECT_FALSE(feed(g, true, 20, 150));
  EXPECT_FALSE(feed(g, false, 160, 250));
  EXPECT_TRUE(g.sample(false, 260));
  EXPECT_EQ(g.verdict(), V::ReleasedEarly);
  EXPECT_EQ(g.heldMs(), 130u);
}

TEST(WakeGate, ABounceShorterThanTheDebounceIsTheSamePress) {
  WakeGate g(kLongOnly, 300);
  EXPECT_FALSE(feed(g, true, 20, 100));
  EXPECT_FALSE(g.sample(false, 110));
  EXPECT_FALSE(feed(g, true, 130, 290));
  EXPECT_TRUE(g.sample(true, 300));
  EXPECT_EQ(g.verdict(), V::LongHold);
}

// Two taps where only a long hold wakes: the first seen from the gate's first sample, a short gap, the second still
// down at the threshold. Taken for one press, they woke the device as a long hold.
TEST(WakeGate, ASecondPressAfterTheDebounceIsRefusedWhereNoDoubleIsArmed) {
  WakeGate g(kLongOnly, 300);
  EXPECT_FALSE(feed(g, true, 60, 220));
  EXPECT_FALSE(feed(g, false, 230, 280));
  EXPECT_TRUE(g.sample(true, 290));
  EXPECT_EQ(g.verdict(), V::ReleasedEarly);
  EXPECT_EQ(g.decidedAtMs(), 290u);
  EXPECT_EQ(g.heldMs(), 160u);
  EXPECT_TRUE(g.sample(true, 300));  // decided: the second press reaching the threshold changes nothing
  EXPECT_EQ(g.verdict(), V::ReleasedEarly);
}

TEST(WakeGate, ASecondPressAfterTheDebounceIsADoubleClick) {
  WakeGate g(kDouble, 300);
  EXPECT_FALSE(feed(g, true, 20, 100));
  EXPECT_FALSE(feed(g, false, 110, 130));
  EXPECT_TRUE(g.sample(true, 140));
  EXPECT_EQ(g.verdict(), V::DoubleClick);
}

TEST(WakeGate, ASecondPressInsideTheDebounceIsABounce) {
  WakeGate g(kDouble, 300);
  EXPECT_FALSE(feed(g, true, 20, 100));
  EXPECT_FALSE(g.sample(false, 110));
  EXPECT_FALSE(g.sample(true, 130));
  EXPECT_FALSE(feed(g, true, 140, 290));
  EXPECT_TRUE(g.sample(true, 300));
  EXPECT_EQ(g.verdict(), V::LongHold);
}

TEST(WakeGate, NoSecondPressInsideTheWindowIsRefused) {
  WakeGate g(kDouble, 300);
  EXPECT_FALSE(feed(g, true, 20, 100));
  EXPECT_FALSE(feed(g, false, 110, 400));
  EXPECT_TRUE(g.sample(false, 410));
  EXPECT_EQ(g.verdict(), V::NoSecondPress);
}

TEST(WakeGate, AnOriginCountsTheHoldFromThere) {
  WakeGate g(kLongOnly, 300, 0, 5000);
  EXPECT_FALSE(g.sample(true, 5000));
  EXPECT_FALSE(feed(g, true, 5010, 5290));
  EXPECT_TRUE(g.sample(true, 5300));
  EXPECT_EQ(g.verdict(), V::LongHold);
  EXPECT_EQ(g.decidedAtMs(), 5300u);

  // Without an origin the same press counts from the app's start, and is long enough at once.
  WakeGate g0(kLongOnly, 300);
  EXPECT_TRUE(g0.sample(true, 5000));
  EXPECT_EQ(g0.verdict(), V::LongHold);
}

TEST(WakeGate, VerdictsKeepTheirStoredValues) {
  // /.crosspoint/bootdiag.bin stores these values: append only.
  EXPECT_EQ(static_cast<int>(V::NotPressed), 0);
  EXPECT_EQ(static_cast<int>(V::ShortPress), 1);
  EXPECT_EQ(static_cast<int>(V::LongHold), 2);
  EXPECT_EQ(static_cast<int>(V::DoubleClick), 3);
  EXPECT_EQ(static_cast<int>(V::ReleasedEarly), 4);
  EXPECT_EQ(static_cast<int>(V::NoSecondPress), 5);
}

// FreshPress: a press that began after the last one ended.

// Samples the released pin every POLL_INTERVAL_MS from `from` to `to`, inclusive; true if any sample said "new press".
bool release(FreshPress& p, const unsigned long from, const unsigned long to) {
  bool fresh = false;
  for (unsigned long t = from; t <= to; t += WakeGate::POLL_INTERVAL_MS) fresh = p.sample(false, t) || fresh;
  return fresh;
}

TEST(FreshPress, ReleasedAtTheStartAnyPressIsNew) {
  FreshPress p(true);
  EXPECT_TRUE(p.sample(true, 0));
}

TEST(FreshPress, HeldAtTheStartTheHoldIsNotNew) {
  FreshPress p(false);
  for (unsigned long t = 0; t <= 1000; t += 10) EXPECT_FALSE(p.sample(true, t)) << t;
}

TEST(FreshPress, AReleaseShorterThanTheWindowDoesNotArm) {
  FreshPress p(false);
  EXPECT_FALSE(p.sample(true, 0));
  EXPECT_FALSE(release(p, 10, 190));
  EXPECT_FALSE(p.sample(true, 200));
}

TEST(FreshPress, AStableReleaseArmsIt) {
  FreshPress p(false);
  EXPECT_FALSE(p.sample(true, 0));
  EXPECT_FALSE(release(p, 10, 210));
  EXPECT_TRUE(p.sample(true, 220));
}

TEST(FreshPress, ABounceRestartsTheWindow) {
  FreshPress p(false);
  EXPECT_FALSE(release(p, 10, 100));
  EXPECT_FALSE(p.sample(true, 110));
  EXPECT_FALSE(release(p, 120, 310));
  EXPECT_FALSE(p.sample(true, 315));
  EXPECT_FALSE(release(p, 320, 520));
  EXPECT_TRUE(p.sample(true, 530));
}

TEST(FreshPress, OnceArmedEveryPressIsNew) {
  FreshPress p(true);
  EXPECT_TRUE(p.sample(true, 0));
  EXPECT_FALSE(p.sample(false, 10));
  EXPECT_TRUE(p.sample(true, 20));
}

TEST(FreshPress, AReleaseAfterARefusalArmsItAgain) {
  // The caller's reset after the gate refused a press; samples start at 0, a valid time.
  FreshPress p = FreshPress(false);
  EXPECT_FALSE(release(p, 0, 200));
  EXPECT_TRUE(p.sample(true, 210));
}

// A pin read at fixed steps: reading i is pressedAt[i], the last one repeating; the waits only add up.
struct ScriptedPin {
  std::vector<bool> pressedAt;
  size_t reads = 0;
  unsigned long waitedMs = 0;
};

bool releasedOn(ScriptedPin& pin) {
  return releasedThroughout([&] { return pin.pressedAt[std::min(pin.reads++, pin.pressedAt.size() - 1)]; },
                            [&](const unsigned long ms) { pin.waitedMs += ms; });
}

TEST(ReleasedThroughout, APinReleasedAcrossTheBounceWindowIsReleased) {
  ScriptedPin pin{{false}};
  EXPECT_TRUE(releasedOn(pin));
  EXPECT_GE(pin.waitedMs, WakeGate::BOUNCE_TOLERANCE_MS);
}

TEST(ReleasedThroughout, AHeldPinIsNotReleasedAndCostsNoWait) {
  ScriptedPin pin{{true}};
  EXPECT_FALSE(releasedOn(pin));
  EXPECT_EQ(pin.reads, 1u);
  EXPECT_EQ(pin.waitedMs, 0u);
}

TEST(ReleasedThroughout, AHoldWhoseFirstReadingIsABounceIsNotReleased) {
  // The sleep hold still down at the restart, first read inside a contact bounce: released for 40 ms, then held.
  ScriptedPin pin{{false, false, false, false, false, true}};
  EXPECT_FALSE(releasedOn(pin));
}

TEST(ReleasedThroughout, APressAtTheWindowsLastReadingCounts) {
  // Readings every POLL_INTERVAL_MS from 0 to BOUNCE_TOLERANCE_MS inclusive: the last one is pressed.
  std::vector<bool> readings(WakeGate::BOUNCE_TOLERANCE_MS / WakeGate::POLL_INTERVAL_MS, false);
  readings.push_back(true);
  ScriptedPin pin{readings};
  EXPECT_FALSE(releasedOn(pin));
}

// WakeWatch: FreshPress and a WakeGate for each new press, one reading at a time, never waiting.
bool feed(WakeWatch& w, const bool pressed, const unsigned long from, const unsigned long to) {
  bool accepted = false;
  for (unsigned long t = from; t <= to; t += WakeGate::POLL_INTERVAL_MS) accepted = w.sample(pressed, t) || accepted;
  return accepted;
}

TEST(WakeWatch, NothingPressedIsNothingAccepted) {
  WakeWatch w(kLongOnly, 300, true);
  EXPECT_FALSE(feed(w, false, 0, 2000));
  EXPECT_FALSE(w.accepted());
  EXPECT_EQ(w.refusals(), 0u);
}

TEST(WakeWatch, AHoldIsAcceptedOnceItLastsTheRequiredTimeFromItsFirstReading) {
  WakeWatch w(kLongOnly, 300, true);
  EXPECT_FALSE(feed(w, false, 0, 90));
  EXPECT_FALSE(feed(w, true, 100, 390));
  EXPECT_TRUE(w.sample(true, 400));
  EXPECT_TRUE(w.accepted());
  EXPECT_EQ(w.verdict(), V::LongHold);
}

TEST(WakeWatch, TheSleepHoldStillDownAtTheStartIsNotAPress) {
  WakeWatch w(kLongOnly, 300, false);
  EXPECT_FALSE(feed(w, true, 0, 3000));
  EXPECT_FALSE(w.accepted());
  EXPECT_EQ(w.refusals(), 0u);
}

TEST(WakeWatch, APressAfterTheSleepHoldIsLetGoCounts) {
  WakeWatch w(kLongOnly, 300, false);
  EXPECT_FALSE(feed(w, true, 0, 500));
  EXPECT_FALSE(feed(w, false, 510, 800));  // longer than FreshPress::RELEASE_STABLE_MS
  EXPECT_FALSE(feed(w, true, 810, 1100));
  EXPECT_TRUE(w.sample(true, 1110));
  EXPECT_EQ(w.verdict(), V::LongHold);
}

TEST(WakeWatch, ARefusedTapIsCountedAndAHoldAfterItWakes) {
  WakeWatch w(kLongOnly, 300, true);
  EXPECT_FALSE(feed(w, true, 100, 150));
  EXPECT_FALSE(feed(w, false, 160, 300));  // refused BOUNCE_TOLERANCE_MS after the release, at 260
  EXPECT_EQ(w.refusals(), 1u);
  EXPECT_EQ(w.lastRefusal(), V::ReleasedEarly);
  EXPECT_FALSE(feed(w, false, 310, 600));  // released long enough for the next press to be new
  EXPECT_FALSE(feed(w, true, 610, 900));
  EXPECT_TRUE(w.sample(true, 910));
  EXPECT_EQ(w.verdict(), V::LongHold);
  EXPECT_EQ(w.refusals(), 1u);
}

TEST(WakeWatch, AHoldRightAfterARefusalIsNotNewUntilAReleaseBetween) {
  // The tap is refused at 260; a press at 270 has had no stable release since, so it is the same old press.
  WakeWatch w(kLongOnly, 300, true);
  EXPECT_FALSE(feed(w, true, 100, 150));
  EXPECT_FALSE(feed(w, false, 160, 260));
  EXPECT_EQ(w.refusals(), 1u);
  EXPECT_FALSE(feed(w, true, 270, 1500));
  EXPECT_FALSE(w.accepted());
}

TEST(WakeWatch, ADoubleTapIsRefusedWhereOnlyAHoldWakes) {
  WakeWatch w(kLongOnly, 300, true);
  EXPECT_FALSE(feed(w, true, 100, 150));
  EXPECT_FALSE(feed(w, false, 160, 200));
  EXPECT_FALSE(feed(w, true, 210, 1500));  // the second tap, held on: refused at 210, then not new until let go
  EXPECT_FALSE(w.accepted());
  EXPECT_EQ(w.refusals(), 1u);
  EXPECT_EQ(w.lastRefusal(), V::ReleasedEarly);
}

TEST(WakeWatch, ADoubleClickWakesWhereItIsTheGesture) {
  WakeWatch w(kDouble, 300, true);
  EXPECT_FALSE(feed(w, true, 100, 150));
  EXPECT_FALSE(feed(w, false, 160, 220));
  EXPECT_TRUE(w.sample(true, 230));
  EXPECT_EQ(w.verdict(), V::DoubleClick);
}

TEST(WakeWatch, OnceAcceptedLaterReadingsChangeNothing) {
  WakeWatch w(kShort, 300, true);
  EXPECT_TRUE(w.sample(true, 100));
  EXPECT_EQ(w.verdict(), V::ShortPress);
  EXPECT_TRUE(feed(w, false, 110, 1000));
  EXPECT_TRUE(feed(w, true, 1010, 2000));
  EXPECT_EQ(w.verdict(), V::ShortPress);
  EXPECT_EQ(w.refusals(), 0u);
}

// judging(): the events boot ends only once the press it caught mid-judgement has its verdict.
TEST(WakeWatch, AHoldIsJudgedFromItsFirstReadingUntilItsVerdict) {
  WakeWatch w(kLongOnly, 300, true);
  EXPECT_FALSE(feed(w, false, 0, 90));
  EXPECT_FALSE(w.judging());
  EXPECT_FALSE(w.sample(true, 100));
  EXPECT_TRUE(w.judging());
  EXPECT_FALSE(feed(w, true, 110, 390));
  EXPECT_TRUE(w.judging());
  EXPECT_TRUE(w.sample(true, 400));
  EXPECT_FALSE(w.judging());
}

TEST(WakeWatch, ARefusedTapIsJudgedUntilItsRefusal) {
  WakeWatch w(kLongOnly, 300, true);
  EXPECT_FALSE(feed(w, true, 0, 50));
  EXPECT_TRUE(w.judging());
  // Released at 60: ReleasedEarly once the release has lasted BOUNCE_TOLERANCE_MS.
  EXPECT_FALSE(feed(w, false, 60, 150));
  EXPECT_TRUE(w.judging());
  EXPECT_FALSE(w.sample(false, 160));
  EXPECT_FALSE(w.judging());
  EXPECT_EQ(w.refusals(), 1u);
}

TEST(WakeWatch, TheSleepHoldStillDownIsNotBeingJudged) {
  WakeWatch w(kLongOnly, 300, false);
  EXPECT_FALSE(feed(w, true, 0, 1000));
  EXPECT_FALSE(w.judging());
}

}  // namespace
