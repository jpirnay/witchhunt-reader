// ToggleNoticeGate::step: when the message a toggle action asked for ("Touch Lock: On") goes on the panel, waits, or is
// given up.
#include <gtest/gtest.h>

#include "util/ToggleNoticeGate.h"

namespace {

using ToggleNoticeGate::Asked;
using ToggleNoticeGate::Now;
using ToggleNoticeGate::Step;
using ToggleNoticeGate::step;

Asked asked(const bool afterFrame) {
  Asked a;
  a.atMs = 1000;
  a.activityChanges = 7;
  a.renderPasses = 20;
  a.afterFrame = afterFrame;
  return a;
}

// Every pass put a frame on the panel.
Now now(const unsigned long ms, const uint32_t renderPasses = 20, const bool busy = false,
        const uint32_t activityChanges = 7) {
  Now n;
  n.ms = ms;
  n.activityChanges = activityChanges;
  n.renderPasses = renderPasses;
  n.framePasses = renderPasses;
  n.busy = busy;
  return n;
}

// Touch Lock, Touch Navigation: nothing on the screen changes, so the message goes up as soon as the screen is idle.
TEST(ToggleNoticeGate, PaintsOnAnIdleScreen) { EXPECT_EQ(step(asked(false), now(1000)), Step::Paint); }

TEST(ToggleNoticeGate, WaitsWhileTheScreenIsBusy) {
  EXPECT_EQ(step(asked(false), now(1200, 20, /*busy=*/true)), Step::Wait);
  EXPECT_EQ(step(asked(false), now(1400, 20, /*busy=*/false)), Step::Paint);
}

// Auto Page Turn, a page laid out again: the frame the switch asked for would draw over a message painted before it.
TEST(ToggleNoticeGate, WaitsForTheFrameTheSwitchAskedFor) {
  EXPECT_EQ(step(asked(true), now(1100, /*renderPasses=*/20)), Step::Wait);
  EXPECT_EQ(step(asked(true), now(1300, 21, /*busy=*/true)), Step::Wait);
  EXPECT_EQ(step(asked(true), now(1500, 21, /*busy=*/false)), Step::Paint);
}

// The message was about the screen it was asked on.
TEST(ToggleNoticeGate, IsGivenUpOnAnotherScreen) {
  EXPECT_EQ(step(asked(false), now(1100, 20, false, /*activityChanges=*/8)), Step::Drop);
}

TEST(ToggleNoticeGate, IsGivenUpAfterWaitingTooLong) {
  const unsigned long late = 1000 + ToggleNoticeGate::kMaxWaitMs + 1;
  EXPECT_EQ(step(asked(true), now(late, 20)), Step::Drop);
  EXPECT_EQ(step(asked(false), now(late, 20, /*busy=*/true)), Step::Drop);
}

// A message to be read ("Could not delete") has no age: it waits as long as the screen it is about is there.
TEST(ToggleNoticeGate, AMessageToBeReadWaitsOutALongBusyTime) {
  const unsigned long late = 1000 + ToggleNoticeGate::kMaxWaitMs + 1;
  Asked a = asked(false);
  a.untilPress = true;
  EXPECT_EQ(step(a, now(late, 20, /*busy=*/true)), Step::Wait);
  EXPECT_EQ(step(a, now(late, 20, /*busy=*/false)), Step::Paint);
  EXPECT_EQ(step(a, now(late, 20, /*busy=*/true, /*activityChanges=*/8)), Step::Drop);
}

// millis() runs over after 49 days: the wait is measured across it.
TEST(ToggleNoticeGate, MeasuresTheWaitAcrossTheClockWrapping) {
  Asked a = asked(false);
  a.atMs = static_cast<unsigned long>(-500);
  EXPECT_EQ(step(a, now(100)), Step::Paint);
}

// A profile that was not saved: nothing else says so, so the message waits out the screen the bars closed to open, and
// a chapter laid out for longer than an ordinary message waits.
TEST(ToggleNoticeGate, AMessageThatMustBeSeenIsNeverGivenUp) {
  Asked a = asked(true);
  a.mustBeSeen = true;
  const unsigned long late = 1000 + ToggleNoticeGate::kMaxWaitMs + 1;
  EXPECT_EQ(step(a, now(late, 20)), Step::Wait);
  EXPECT_EQ(step(a, now(late, 21, /*busy=*/true)), Step::Wait);
  EXPECT_EQ(step(a, now(late, 21)), Step::Paint);
  EXPECT_EQ(step(a, now(1100, 21, false, /*activityChanges=*/8)), Step::Paint);
  // Not before the new screen's first frame, which would draw over it.
  EXPECT_EQ(step(a, now(1100, 20, false, /*activityChanges=*/8)), Step::Wait);
}

// The frame on the panel is lent to a chapter build (the C3s): it cannot be painted over.
Now lent(const unsigned long ms, const bool screenDraws, const uint32_t renderPasses = 20, const bool busy = false) {
  Now n = now(ms, renderPasses, busy);
  n.frameLent = true;
  n.screenDraws = screenDraws;
  return n;
}

// The X3 with a book of one 369 KB chapter: laying it out took longer than the message waits, and Next Profile named no
// profile. The reader can draw the build's page again, with the name over it.
TEST(ToggleNoticeGate, IsHandedToAScreenThatCanDrawItWhileTheFrameIsLent) {
  EXPECT_EQ(step(asked(false), lent(1200, /*screenDraws=*/true)), Step::Hand);
  EXPECT_EQ(step(asked(false), lent(1200, /*screenDraws=*/false)), Step::Wait);
  EXPECT_EQ(step(asked(false), lent(1200, true, 20, /*busy=*/true)), Step::Wait);
  EXPECT_EQ(step(asked(true), lent(1200, true, /*renderPasses=*/20)), Step::Wait) << "the frame it is about first";
  EXPECT_EQ(step(asked(true), lent(1200, true, /*renderPasses=*/21)), Step::Hand);
  EXPECT_EQ(step(asked(false), lent(1000 + ToggleNoticeGate::kMaxWaitMs + 1, false)), Step::Drop);
}

// A Bluetooth remote linked on the C3s has the frame lent for hours: "Could not delete" is not to come up at its end.
// Lent to a chapter build for as long, the frame comes back, and the reader is busy meanwhile.
TEST(ToggleNoticeGate, AMessageToBeReadIsGivenUpWhereTheFrameStaysOutOfReach) {
  Asked a = asked(false);
  a.untilPress = true;
  const unsigned long late = 1000 + ToggleNoticeGate::kMaxOutOfReachMs + 1;
  EXPECT_EQ(step(a, lent(late - 1, /*screenDraws=*/false)), Step::Wait);
  EXPECT_EQ(step(a, lent(late, /*screenDraws=*/false)), Step::Drop);
  EXPECT_EQ(step(a, lent(late, /*screenDraws=*/true)), Step::Hand);
  EXPECT_EQ(step(a, lent(late, /*screenDraws=*/false, 20, /*busy=*/true)), Step::Wait);
  a.mustBeSeen = true;
  EXPECT_EQ(step(a, lent(late, /*screenDraws=*/false)), Step::Wait);
}

using ToggleNoticeGate::Clear;
using ToggleNoticeGate::clear;
using ToggleNoticeGate::kShowMs;
using ToggleNoticeGate::Shown;

Shown shown() {
  Shown s;
  s.atMs = 1000;
  s.activityChanges = 7;
  s.framePasses = 20;
  return s;
}

// Issue #930: in a book nothing draws until the next page turn, so the message has to take itself down.
TEST(ToggleNoticeGate, StaysUpThenAsksTheScreenForAFrame) {
  EXPECT_EQ(clear(shown(), now(1000)), Clear::Keep);
  EXPECT_EQ(clear(shown(), now(1000 + kShowMs - 1)), Clear::Keep);
  EXPECT_EQ(clear(shown(), now(1000 + kShowMs)), Clear::Redraw);
}

// A page turn, a move in a list: that frame drew over it, and a second one would only cost a refresh.
TEST(ToggleNoticeGate, IsGoneOnceTheScreenDrewAgain) {
  EXPECT_EQ(clear(shown(), now(1200, /*renderPasses=*/21)), Clear::Gone);
  EXPECT_EQ(clear(shown(), now(1000 + kShowMs, /*renderPasses=*/21)), Clear::Gone);
}

TEST(ToggleNoticeGate, IsGoneOnAnotherScreen) {
  EXPECT_EQ(clear(shown(), now(1200, 20, false, /*activityChanges=*/8)), Clear::Gone);
}

// Busy: a frame is already on its way, or the panel's frame is lent to a chapter build. Waited for, not given up.
TEST(ToggleNoticeGate, WaitsForABusyScreenBeforeAskingForAFrame) {
  EXPECT_EQ(clear(shown(), now(1000 + kShowMs, 20, /*busy=*/true)), Clear::Keep);
  EXPECT_EQ(clear(shown(), now(1000 + 4 * kShowMs, 20, /*busy=*/true)), Clear::Keep);
  EXPECT_EQ(clear(shown(), now(1000 + 4 * kShowMs, 20, /*busy=*/false)), Clear::Redraw);
}

TEST(ToggleNoticeGate, MeasuresTheTimeUpAcrossTheClockWrapping) {
  Shown s = shown();
  s.atMs = static_cast<unsigned long>(-500);
  EXPECT_EQ(clear(s, now(100)), Clear::Keep);
  EXPECT_EQ(clear(s, now(kShowMs - 500)), Clear::Redraw);
}

// Its time runs from the screen's frame with it, not from the moment the screen took it over.
TEST(ToggleNoticeGate, AMessageTheScreenDrawsCountsFromThatFrame) {
  Shown s = shown();
  s.awaitsFrame = true;
  EXPECT_EQ(clear(s, lent(1100, true, 20, /*busy=*/true)), Clear::Keep);
  EXPECT_EQ(clear(s, lent(1000 + 2 * kShowMs, true, 21, /*busy=*/true)), Clear::Keep);
  EXPECT_EQ(clear(s, lent(1600, true, 21)), Clear::Arrived);
  EXPECT_EQ(clear(s, now(1200, 20, false, /*activityChanges=*/8)), Clear::Gone);
}

// Asking for a frame takes back what is lent out, so only a screen that draws beside the build is asked.
TEST(ToggleNoticeGate, IsTakenDownWhileTheFrameIsLentOnlyByAScreenThatDraws) {
  EXPECT_EQ(clear(shown(), lent(1000 + kShowMs, /*screenDraws=*/true)), Clear::Redraw);
  EXPECT_EQ(clear(shown(), lent(1000 + kShowMs, /*screenDraws=*/false)), Clear::Keep);
  EXPECT_EQ(clear(shown(), lent(1000 + kShowMs - 1, true)), Clear::Keep);
}

// A message to be read, not glanced at (the sleep join's notice): it stays until a press or a tap.
Shown untilPress() {
  Shown s = shown();
  s.untilPress = true;
  s.presses = 4;
  return s;
}

Now pressed(const unsigned long ms, const uint32_t renderPasses, const bool busy = false) {
  Now n = now(ms, renderPasses, busy);
  n.presses = 5;
  return n;
}

TEST(ToggleNoticeGate, AMessageUntilAPressStaysUpWithoutOne) {
  Now n = now(1000 + kShowMs + 600000);
  n.presses = 4;
  EXPECT_EQ(clear(untilPress(), n), Clear::Keep);
}

// The X3, 2026-12-06: the reader's clock tick drew the page again 5 s after the notice went up, and took it down.
TEST(ToggleNoticeGate, AMessageUntilAPressIsPaintedAgainOverAFrameNobodyAskedFor) {
  Now n = now(1000 + 5000, /*renderPasses=*/21);
  n.presses = 4;
  EXPECT_EQ(clear(untilPress(), n), Clear::Repaint);
}

TEST(ToggleNoticeGate, AMessageUntilAPressWaitsForTheFrameOverItToBeOnThePanel) {
  Now n = now(1000 + 5000, /*renderPasses=*/21, /*busy=*/true);
  n.presses = 4;
  EXPECT_EQ(clear(untilPress(), n), Clear::Keep);
}

TEST(ToggleNoticeGate, AMessageUntilAPressWaitsForTheLentFrameToBePaintedAgain) {
  Now n = lent(1000 + 5000, /*screenDraws=*/false, /*renderPasses=*/21);
  n.presses = 4;
  EXPECT_EQ(clear(untilPress(), n), Clear::Keep);
  n.screenDraws = true;
  EXPECT_EQ(clear(untilPress(), n), Clear::Repaint);
}

TEST(ToggleNoticeGate, AMessageUntilAPressIsGoneOnceThePressDrewOverIt) {
  EXPECT_EQ(clear(untilPress(), pressed(1200, /*renderPasses=*/21)), Clear::Gone);
}

// A press the screen drew nothing for: the message asks for the frame that takes it down.
TEST(ToggleNoticeGate, AMessageUntilAPressAsksForAFrameWhenThePressBroughtNone) {
  EXPECT_EQ(clear(untilPress(), pressed(1200, 20, /*busy=*/true)), Clear::Keep);
  EXPECT_EQ(clear(untilPress(), pressed(1200, 20, /*busy=*/false)), Clear::Redraw);
}

TEST(ToggleNoticeGate, AMessageUntilAPressIsGoneOnAnotherScreen) {
  Now n = now(1200, 20, false, /*activityChanges=*/8);
  n.presses = 4;
  EXPECT_EQ(clear(untilPress(), n), Clear::Gone);
}

// A toggle's message is not one to be read: a frame takes it down whatever the presses.
TEST(ToggleNoticeGate, AToggleMessageIgnoresThePresses) {
  EXPECT_EQ(clear(shown(), pressed(1200, /*renderPasses=*/21)), Clear::Gone);
  EXPECT_EQ(clear(shown(), pressed(1200, 20)), Clear::Keep);
}

// In a book the message costs the next page drawn ahead its place in the write buffer, and the reader draws it there
// again at once: a pass that puts nothing on the panel. The message is still up after it.
Now drewAhead(const unsigned long ms) {
  Now n = now(ms);
  n.renderPasses = 21;
  n.presses = 4;
  return n;
}

TEST(ToggleNoticeGate, IsStillUpAfterAPassThatPutNothingOnThePanel) {
  EXPECT_EQ(clear(shown(), drewAhead(1200)), Clear::Keep);
  EXPECT_EQ(clear(shown(), drewAhead(1000 + kShowMs)), Clear::Redraw);
}

TEST(ToggleNoticeGate, AMessageUntilAPressIsNotPaintedAgainAfterAPassThatPutNothingOnThePanel) {
  EXPECT_EQ(clear(untilPress(), drewAhead(1000 + 5000)), Clear::Keep);
  Now read = drewAhead(1000 + 5000);
  read.presses = 5;
  EXPECT_EQ(clear(untilPress(), read), Clear::Redraw);
}

// The reader bars opened over a page with "Profile: Large" on it kept half of the message beside them (Murphy M3).
TEST(ToggleNoticeGate, IsOnTheFrameUntilTheScreenDrawsAnother) {
  ToggleNoticeGate::Shown shown;
  shown.activityChanges = 7;
  shown.framePasses = 20;
  EXPECT_TRUE(ToggleNoticeGate::onFrame(shown, 7, 20));
  EXPECT_FALSE(ToggleNoticeGate::onFrame(shown, 7, 21)) << "a frame of the screen's own has drawn over it";
  EXPECT_FALSE(ToggleNoticeGate::onFrame(shown, 8, 20)) << "another screen has replaced the one it went up over";
}

// "Touch Lock: On" over the open reader bars stayed until they closed: the pass that was to take it down painted
// nothing, as the bars had not changed. That pass still finds it on the frame.
TEST(ToggleNoticeGate, IsStillOnTheFrameInThePassThatTakesItDown) {
  const Now due = now(1000 + kShowMs);
  ASSERT_EQ(clear(shown(), due), Clear::Redraw);
  EXPECT_TRUE(ToggleNoticeGate::onFrame(shown(), due.activityChanges, due.framePasses));
}

// A message the page itself is to draw, during a chapter's build: the bars opened before the loop noted which frame it
// came with.
TEST(ToggleNoticeGate, IsOnTheFrameFromTheHandover) {
  Shown handed = shown();
  handed.awaitsFrame = true;
  EXPECT_TRUE(ToggleNoticeGate::onFrame(handed, handed.activityChanges, handed.framePasses));
  EXPECT_TRUE(ToggleNoticeGate::onFrame(handed, handed.activityChanges, handed.framePasses + 1));
  EXPECT_FALSE(ToggleNoticeGate::onFrame(handed, handed.activityChanges + 1, handed.framePasses + 1));
}

}  // namespace
