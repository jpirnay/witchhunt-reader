#pragma once

#include <CooperativeAbort.h>
#include <GfxRenderer.h>
#include <HalCapabilities.h>
#include <HalPowerManager.h>

#include <atomic>

#include "BuildDuringRefresh.h"
#include "ButtonEventManager.h"
#include "ReaderBuildSliceGate.h"
#include "activities/RenderLock.h"

// One slice of a reader's build on the loop task: the gate that lets it start, and the locks it runs under. Its users:
// the TXT and Markdown page index (LineReaderActivity::serviceIndexBuild) and EPUB's Background-C chapter build
// (EpubReaderActivity::stepCurrentSectionBuild). What is only the caller's (its state checks, clearFontAccumulation)
// stays in its step.
//
// The order matters:
// 1. Input first (InputFirst.h), before the lock: a press on its way to a turn holds the slice without touching the
//    render lock, which the turn is about to need, and whose give-back runs its release hook (RenderLock.h).
// 2. A held lock is seen without taking it (peek); then it is tried, never waited for: a render pass holds it for the
//    whole pass, and a loop task blocked on it services no input. A pass that takes it between the two costs this
//    slice, and the next loop pass runs it.
// 3. The refresh is read with the lock held: no pass starts one meanwhile, so the answer holds for the slice. Read
//    before, a pass could start one in between, as the EPUB pass lets the lock go for its waveform wait.
// 4. The power lock last, around the caller's work alone. A build long enough to matter has run past
//    IDLE_DOWNCLOCK_MS without a press, so the idle saver has dropped the CPU to LOW_POWER_FREQ, and the budget is
//    checked only between pieces of work (lane C: ~1 KB chunks of the chapter), so at that clock one piece overruns it.
// The decision itself, apart from the hardware, is ReaderBuildSliceGate.h's.
namespace ReaderBuildSlice {

// The press between the button going down and the turn it becomes. turnWaiting is the caller's: the line readers'
// queued render (Activity::isUpdateSuperseded()), lane C's turn waiting for the lock (pageTurnWaitingForLock_).
inline InputFirst::Press pressInFlight(const ButtonEventManager& buttons, const bool turnWaiting) {
  InputFirst::Press press;
  press.down = CooperativeAbort::shouldAbortLongTask();
  press.gestureOpen = buttons.isGestureInFlight();
  press.turnWaiting = turnWaiting;
  return press;
}

// skipLoopDelay(): a slice of `work` could start now, as far as the lock and the press tell.
inline bool sliceWouldRun(const InputFirst::Work work, const InputFirst::Press& press) {
  return wouldRun(RenderLock::peek(), work, press);
}

// What the caller knows of the slice it asks for.
struct Request {
  InputFirst::Work work = InputFirst::Work::ChapterForPage;
  InputFirst::Press press;
  // BuildDuringRefresh::Slice::buildPageWaitOffBus: the pending refresh is the build page's, waited for off the bus
  // (lane C's buildPageWaitOffBus_). Read with the lock held: the render task sets it under the lock and clears it
  // after the refresh, so a reading taken before could be the last refresh's. The line readers leave no such refresh.
  const std::atomic<bool>* buildPageWaitOffBus = nullptr;
};

// Runs `step` once, with the render lock and HalPowerManager::Lock held, if a slice may start. True when it ran.
template <typename Step>
bool run(const GfxRenderer& renderer, const Request& request, Step&& step) {
  if (!InputFirst::mayRunSlice(request.work, request.press)) return false;
  if (RenderLock::peek()) return false;
  RenderLock lock(RenderLock::Mode::Try);
  BuildDuringRefresh::Slice refresh;
  refresh.refreshPending = lock.ownsLock() && renderer.isRefreshPending();
  // cppcheck-suppress knownConditionTrueFalse ; a constant of each board: false on a C3 build, true on the X4 Pro
  refresh.cardOffPanelBus = HalCapabilities::decodesThroughRefresh();
  refresh.buildPageWaitOffBus =
      request.buildPageWaitOffBus != nullptr && request.buildPageWaitOffBus->load(std::memory_order_acquire);
  if (!mayStart(!lock.ownsLock(), BuildDuringRefresh::sliceWaits(refresh), request.work, request.press)) return false;
  HalPowerManager::Lock powerLock;
  step();
  return true;
}

}  // namespace ReaderBuildSlice
