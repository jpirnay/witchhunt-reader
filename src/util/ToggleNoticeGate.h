#pragma once

#include <cstdint>

// When the message a toggle action asked for (ToggleNotice) goes on the panel. Apart from the code that paints it, so
// the host can test it (test/toggle_notice).
namespace ToggleNoticeGate {

// Hand: the screen draws it into its own next frame (Activity::drawMessageInNextFrame).
enum class Step : uint8_t { Wait, Paint, Hand, Drop };

// The moment the message was asked for.
struct Asked {
  unsigned long atMs = 0;
  uint32_t activityChanges = 0;  // ActivityManager::activityChangeCount()
  uint32_t renderPasses = 0;     // ActivityManager::renderPassCount()
  bool afterFrame = false;       // the switch asked for a frame of its own as well
  bool untilPress = false;       // to be read, not glanced at (Shown::untilPress)
  // Something was lost and only this message says so: it is not about the screen it was asked on, and never old news.
  bool mustBeSeen = false;
};

// The loop pass that decides.
struct Now {
  unsigned long ms = 0;
  uint32_t activityChanges = 0;
  uint32_t renderPasses = 0;
  uint32_t framePasses = 0;  // ActivityManager::framePassCount()
  bool busy = false;         // a frame queued, drawn or still going onto the panel, a transition, a press not taken in
  uint32_t presses = 0;      // the button presses and taps the loop has counted (ToggleNotice::notePress())
  // The display's copy of the frame on the panel is lent out (a chapter build on the C3s): nothing can be painted over
  // that frame. A screen that draws a page of its own meanwhile can have the message in it.
  bool frameLent = false;
  bool screenDraws = false;  // it can now (Activity::canDrawMessage)
};

// The frame on the panel is out of reach, and the screen has no page to draw instead.
constexpr bool outOfReach(const Now& now) { return now.frameLent && !now.screenDraws; }

// Past this a switch's new state is old news: a chapter laid out again for Auto Page Turn's status band can keep the
// reader busy that long. A message to be read, a failure among them, waits as long as its screen is there and busy.
constexpr unsigned long kMaxWaitMs = 5000;

// But an idle screen whose frame stays out of reach has it lent for as long as a Bluetooth remote is linked (the C3s'
// radio heap). The message would come up when that ends, long after the press it is about.
constexpr unsigned long kMaxOutOfReachMs = 60000;

constexpr Step step(const Asked& asked, const Now& now) {
  if (!asked.mustBeSeen) {
    // About the screen it was asked on, not the one that has replaced it.
    if (now.activityChanges != asked.activityChanges) return Step::Drop;
    const unsigned long waited = now.ms - asked.atMs;
    if (!asked.untilPress && waited > kMaxWaitMs) return Step::Drop;
    if (!now.busy && outOfReach(now) && waited > kMaxOutOfReachMs) return Step::Drop;
  }
  if (now.busy || outOfReach(now)) return Step::Wait;
  // Painted before the frame the switch asked for (a page laid out again), it would be drawn over at once.
  if (asked.afterFrame && now.renderPasses == asked.renderPasses) return Step::Wait;
  return now.frameLent ? Step::Hand : Step::Paint;
}

// The message on the panel: when it went up, and the screen and frame it went up over.
struct Shown {
  unsigned long atMs = 0;
  uint32_t activityChanges = 0;
  uint32_t framePasses = 0;
  // A message to be read, not glanced at: it stays until a press or a tap, and a frame drawn without one (the reader's
  // clock tick) gets it painted again.
  bool untilPress = false;
  uint32_t presses = 0;  // Now::presses when it went up
  // Handed to the screen (Step::Hand), whose frame with it is not on the panel yet: `atMs` and `framePasses` are to
  // come from it.
  bool awaitsFrame = false;
};

// Repaint: a frame nobody asked for drew over a message that stays until a press; it goes up again over that frame.
// Arrived: the screen's frame with the message is on the panel, and its time runs from now.
enum class Clear : uint8_t { Keep, Redraw, Gone, Repaint, Arrived };

// How long it stays up when nothing else draws over it. In a book nothing does until the next page turn, and the
// message stayed over the page for as long as it was read (issue #930).
constexpr unsigned long kShowMs = 2000;

constexpr Clear clear(const Shown& shown, const Now& now) {
  // Another screen has replaced the one it went up over.
  if (now.activityChanges != shown.activityChanges) return Clear::Gone;
  if (shown.awaitsFrame) return now.busy ? Clear::Keep : Clear::Arrived;
  // Not by any render pass: the reader draws the next page ahead in one, which leaves the panel, and the message on it,
  // as they are.
  const bool drawnOver = now.framePasses != shown.framePasses;
  if (shown.untilPress) {
    // The frame on the panel has to be whole before anything goes over it or asks for another.
    const bool wait = now.busy || outOfReach(now);
    if (now.presses == shown.presses) return drawnOver && !wait ? Clear::Repaint : Clear::Keep;
    // Read: the frame the press brought takes it down, or one asked for when the press brought none.
    if (drawnOver) return Clear::Gone;
    return wait ? Clear::Keep : Clear::Redraw;
  }
  // A frame of the screen's own has already drawn over it.
  if (drawnOver) return Clear::Gone;
  if (now.ms - shown.atMs < kShowMs) return Clear::Keep;
  // A frame is coming anyway, or a press is about to bring one, or a frame asked for now would take back what is lent
  // out (the next chapter's build on the C3s).
  if (now.busy || outOfReach(now)) return Clear::Keep;
  return Clear::Redraw;
}

// Whether the frame on the panel still has the message on it. What is painted over that frame (the reader bars, a
// footnote sheet) covers only a part of it, and the message stayed beside it until it closed: the screen's own frame
// has to be drawn under it then. One handed to the screen counts from the handover: which frame it came with is noted
// only once that frame is up (Clear::Arrived).
constexpr bool onFrame(const Shown& shown, const uint32_t activityChanges, const uint32_t framePasses) {
  return activityChanges == shown.activityChanges && (shown.awaitsFrame || framePasses == shown.framePasses);
}

}  // namespace ToggleNoticeGate
