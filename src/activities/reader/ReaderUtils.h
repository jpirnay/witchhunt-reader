#pragma once

#include <CrossPointSettings.h>
#include <Epub/ProgressPpb.h>
#include <GfxRenderer.h>
#include <HalCapabilities.h>
#include <HalTiltSensor.h>
#include <Logging.h>

#include <algorithm>
#include <cstdint>

#include "BookEnd.h"
#include "IndexingPopupGate.h"
#include "MappedInputManager.h"
#include "components/TapZones.h"
#include "components/themes/PanelMetrics.h"

#if FREEINK_DEVICE_XUEGAO
#include <esp_heap_caps.h>

#include <cstring>

#include "components/UITheme.h"
#endif

namespace ReaderUtils {

constexpr unsigned long GO_HOME_MS = 1000;

#if FREEINK_DEVICE_XUEGAO
// Called under the render lock, only for the page already on screen. The
// write buffer may hold the complete next page, including the other edge
// where drawStatusBar also paints a progress bar.
template <typename Draw>
bool refreshStatusBar(GfxRenderer& renderer, Draw draw, bool forceStatusItems = false) {
  if (!renderer.isPeriodicUpdate() || BoardConfig::ACTIVE.board != BoardConfig::Board::XueGao ||
      renderer.isRefreshPending() || renderer.grayCaptureActive() || renderer.getRenderMode() != GfxRenderer::BW) {
    return false;
  }
  int top, right, bottom, left;
  renderer.getOrientedViewableTRBL(&top, &right, &bottom, &left);
  const int topHeight = UITheme::getStatusBarTopHeight(forceStatusItems);
  const int bottomHeight = UITheme::getStatusBarBottomHeight(forceStatusItems);
  const int bottomY = renderer.getScreenHeight() - bottom - bottomHeight;
  uint8_t* const frame = renderer.getFrameBuffer();
  const size_t size = renderer.getBufferSize();
  if (!frame || !size || (!topHeight && !bottomHeight) || top + topHeight > bottomY) return false;
  auto* saved = static_cast<uint8_t*>(heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!saved) return false;
  memcpy(saved, frame, size);
  memset(frame, 0xFF, size);
  draw();
  // Chapter totals can settle during a deferred tick. Submit the two edges
  // separately so an updated progress bar never includes the page between.
  // The driver skips a band with no changed pixels.
  const int width = renderer.getScreenWidth();
  const bool updated = (!topHeight || renderer.displayWindow(0, top, width, topHeight, true)) &&
                       (!bottomHeight || renderer.displayWindow(0, bottomY, width, bottomHeight + bottom, true));
  memcpy(frame, saved, size);
  heap_caps_free(saved);
  return updated;
}
#endif

// The percent byte a book of pages (TXT, Markdown, XTC) appends to progress.bin, so the home screen can render a
// per-book badge without re-loading the document: 100 on the last page only (BookEnd::pagesPercent), as EPUB.
inline uint8_t pageProgressPercentByte(int currentPage, int totalPages) {
  return static_cast<uint8_t>(BookEnd::pagesPercent(currentPage, totalPages));
}

// Round-half-up percent of a pre-computed progress (used by EPUB, where progress is byte-weighted
// across spine items rather than a simple page ratio).
inline uint8_t fractionProgressPercentByte(const ProgressPpb progress) {
  return static_cast<uint8_t>(progress.percentHalfUp());
}

// The reader's margins, Top & Bottom and Left & Right, added to the panel's viewable insets (getOrientedViewableTRBL)
// in place. The top and bottom are never less than the status bar's height on their side: the bar is drawn in the
// margin. One place for every reader (EPUB, TXT, Markdown) and for the pages they draw for the sleep screen, so they
// all agree on the text area.
// `horizontal` is the left and right margin the page is laid out with: the setting, or a book's own
// (EpubReaderActivity::getEffectiveMarginHorizontal).
inline void addReaderMargins(int& top, int& right, int& bottom, int& left, const int statusBarTop,
                             const int statusBarBottom, const int horizontal = SETTINGS.screenMarginHorizontal) {
  const int vertical = SETTINGS.screenMarginVertical;
  top += std::max(vertical, statusBarTop);
  right += horizontal;
  bottom += std::max(vertical, statusBarBottom);
  left += horizontal;
}

inline void applyOrientation(GfxRenderer& renderer, const uint8_t orientation) {
  switch (orientation) {
    case CrossPointSettings::ORIENTATION::PORTRAIT:
      renderer.setOrientation(GfxRenderer::Orientation::Portrait);
      break;
    case CrossPointSettings::ORIENTATION::LANDSCAPE_CW:
      renderer.setOrientation(GfxRenderer::Orientation::LandscapeClockwise);
      break;
    case CrossPointSettings::ORIENTATION::INVERTED:
      renderer.setOrientation(GfxRenderer::Orientation::PortraitInverted);
      break;
    case CrossPointSettings::ORIENTATION::LANDSCAPE_CCW:
      renderer.setOrientation(GfxRenderer::Orientation::LandscapeCounterClockwise);
      break;
    default:
      break;
  }
}

// A page turn is certain and its refresh will follow: the panel starts powering up now, while the page is drawn. With
// the sunlight fading fix the panel is powered down after every refresh, and its power-on (127 ms on the X3) was the
// largest wait before the refresh started. A no-op while the panel is powered.
inline void powerPanelForTurn() { display.beginPanelPowerOn(); }

// Suppresses input processing on activity entry until the user has released all buttons and a
// clean frame (no pending press/release events) has been observed. Without this, the power-button
// hold used to wake the device leaks into the reader's page-turn handling and triggers a page turn
// or chapter skip (the wake-hold easily exceeds skipChapterMs).
// Each reader holds an instance, calls arm() in onEnter(), and calls shouldDrain() at the top
// of loop() — returning early when it returns true.
// Holds the panel's one-pass text mode for one page's render, pre-render or display. Everything else that
// reaches the panel, a menu or a sleep image, has to find it off: gray planes are staged rather than
// uploaded while it is on.
struct OnePassTextScope {
  explicit OnePassTextScope(const bool on) { display.setOnePassText(on); }
  ~OnePassTextScope() { display.setOnePassText(false); }
  OnePassTextScope(const OnePassTextScope&) = delete;
  OnePassTextScope& operator=(const OnePassTextScope&) = delete;
};

// Holds the panel's book-page hint for one page's render and display: a panel with a reading waveform (the
// Picco's) shows the page with it, one-pass text on or off. It switches nothing else on.
// From CrossPoint Reader's ReaderRefreshScope (crosspoint-reader PR #4362, Justin Mitchell).
struct ReaderRefreshScope {
  ReaderRefreshScope() { display.setReaderRefresh(true); }
  ~ReaderRefreshScope() { display.setReaderRefresh(false); }
  ReaderRefreshScope(const ReaderRefreshScope&) = delete;
  ReaderRefreshScope& operator=(const ReaderRefreshScope&) = delete;
};

struct InputDrainGuard {
  bool active = false;

  void arm() { active = true; }

  bool shouldDrain(const MappedInputManager& input) {
    if (!active) {
      return false;
    }
    using B = MappedInputManager::Button;
    const bool anyHeld = input.isPressed(B::Back) || input.isPressed(B::Confirm) || input.isPressed(B::Left) ||
                         input.isPressed(B::Right) || input.isPressed(B::Up) || input.isPressed(B::Down) ||
                         input.isPressed(B::Power) || input.isPressed(B::PageBack) || input.isPressed(B::PageForward);
    if (anyHeld || input.wasAnyPressed() || input.wasAnyReleased()) {
      return true;
    }
    active = false;
    return false;
  }
};

struct PageTurnResult {
  bool prev;
  bool next;
};

// Tilt gestures only. Button page turns come from ButtonEventManager's Short events,
// which every reader handles in its consumeEvent() loop.
//
// Buttons used to be read here from MappedInputManager::wasReleased() instead. That is a
// per-tick bitmask (HalGPIO::accumPressed_/accumReleased_, OR-ed by the sampler and cleared
// on every gpio.update()), so every release landing inside one slow loop iteration collapsed
// into a single page turn and the surplus presses were dropped. The event queue replays each
// debounced edge discretely with its own timestamp, so nothing is lost. Left/Right already
// took the queue path (they carry a double-click action by default, which suppressed the
// wasReleased branch) while Up/Down took the snapshot path — the two behaved visibly
// differently under fast repeated presses. One path for all four keeps them identical.
inline PageTurnResult detectTiltPageTurn() {
  using TA = CrossPointSettings::TILT_GESTURE_ACTION;
  const bool tiltNegative = SETTINGS.tiltPageTurn && halTiltSensor.wasTiltedForward();
  const bool tiltPositive = SETTINGS.tiltPageTurn && halTiltSensor.wasTiltedBack();
  bool tiltPrev = false;
  bool tiltNext = false;
  auto applyTiltAction = [&](uint8_t action) {
    if (action == TA::TILT_ACT_NEXT_PAGE) {
      tiltNext = true;
    } else if (action == TA::TILT_ACT_PREV_PAGE) {
      tiltPrev = true;
    }
  };
  if (tiltPositive) {
    applyTiltAction(SETTINGS.tiltPositiveAction);
  }
  if (tiltNegative) {
    applyTiltAction(SETTINGS.tiltNegativeAction);
  }
  return {tiltPrev, tiltNext};
}

// Auto-rotate: the orientation the device has settled in, when the setting is on. The reader
// turns to it through its own orientation path (the same one the orientation action takes);
// HalTiltSensor reports a pose once, when it settles, so a reader the user turned by hand stays
// turned until the device is held a new way.
inline bool takeAutoRotation(uint8_t& orientation) {
  return halTiltSensor.takeOrientation(orientation) && SETTINGS.autoRotate &&
         orientation < CrossPointSettings::ORIENTATION_COUNT;
}

// --- Touch page turning ------------------------------------------------------
// Ported from upstream/develop; see docs/contributing/touch-architecture.md,
// "The reader". Header-only and inert on non-touch boards (input.hasTouch() is false
// there), so the readers need no ifdefs.

struct TouchPageTurn {
  bool prev;
  bool next;
  unsigned long heldMs;
};

inline TouchPageTurn detectTouchPageTurn(const GfxRenderer& renderer, const MappedInputManager& input,
                                         const bool rightToLeft = false) {
  TouchPageTurn result{false, false, 0};
  if (!SETTINGS.touchReaderControls || !input.hasTouch()) {
    return result;
  }

  const uint8_t mode = SETTINGS.touchReaderControls;
  if (CrossPointSettings::touchReaderSwipesTurnPages(mode)) {
    // Horizontal swipes turn pages. A slow swipe never becomes a long-press chapter skip. The swipe is read before
    // the tap: the SDK can report both for one contact whose travel sits near the threshold, and that contact turns
    // one page, not two.
    const auto dir = input.wasSwipe();
    if (dir == MappedInputManager::SwipeDir::Left || dir == MappedInputManager::SwipeDir::Right) {
      const TapZones::Turn turn = TapZones::turnForSwipe(dir == MappedInputManager::SwipeDir::Left, rightToLeft);
      result.prev = turn == TapZones::Turn::Back;
      result.next = turn == TapZones::Turn::Forward;
      return result;
    }
    // Swipe alone leaves the taps free for the centred reader-menu zone; Tap Zones + Swipe goes on to them (from
    // PR #855, trungtypo).
    if (!CrossPointSettings::touchReaderTapsTurnPages(mode)) return result;
  }

  int x = 0;
  int y = 0;
  if (!input.wasScreenTapped(x, y)) {
    return result;
  }

  // The held frame: a vertical page draws in the turned one, and this runs on the loop task while it does.
  const GfxRenderer::Orientation held = renderer.getHeldOrientation();
  const int width = renderer.getScreenWidth(held);
  const int height = renderer.getScreenHeight(held);
  // Outer thirds only: the centre column carries the reader-menu tap target
  // (isTouchMenuTap below), so it must not double as a page turn. The vertical
  // bounds keep the menu zone from swallowing the whole centre column.
  if (y < 0 || y >= height) return result;
  const bool inverted = mode == CrossPointSettings::TOUCH_READER_INVERTED_TAP;
  const TapZones::Zone zone = TapZones::zoneFor(x, y, width, height);
  const TapZones::Turn turn = TapZones::turnFor(zone, inverted, rightToLeft);
  result.prev = turn == TapZones::Turn::Back;
  result.next = turn == TapZones::Turn::Forward;
  result.heldMs = input.lastTouchHeldMs();
  return result;
}

// Tap in the centre third: the tap path into the reader menu. The page-turn tap
// zones are the outer horizontal thirds, so the centred rectangle stays free.
inline bool isTouchMenuTap(const GfxRenderer& renderer, const MappedInputManager& input) {
  if (!input.hasTouch()) return false;
  int x = 0;
  int y = 0;
  if (!input.wasScreenTapped(x, y)) return false;
  // The held frame: a vertical page draws in the turned one, and this runs on the loop task while it does.
  const GfxRenderer::Orientation held = renderer.getHeldOrientation();
  const int width = renderer.getScreenWidth(held);
  const int height = renderer.getScreenHeight(held);
  return TapZones::zoneFor(x, y, width, height) == TapZones::Zone::Centre;
}

// Reader menu opens on the menu edge-swipe or a centre-third tap.
//
// Neither is gated on touchReaderControls: that setting chooses how touch turns PAGES
// (swipe / tap / inverted tap / off) and is read by detectTouchPageTurn, which is the only
// thing it should govern. Tying the menu to it as well meant switching page-turn touch off
// -- the setting you reach for when reading with a palm on the glass -- also removed the
// menu, with no separate way to get it back. The centre-third tap keeps its own switch
// (bind Tap centre to "Ignore (do nothing)"), so a stray brush is still opt-out, and Confirm (plus the capacitive
// Home key on X4 Pro) reaches the menu on any board.
// Ported from crosspoint-reader PR #3319 (adiskill <adiskill00@gmail.com>).
inline bool isTouchMenuGesture(const GfxRenderer& renderer, const MappedInputManager& input) {
  return (input.hasTouch() && input.wasMenuGesture()) || isTouchMenuTap(renderer, input);
}

// Where a reader's one-line message goes. A fixed 300 is below the bottom of a landscape 240 px panel.
inline int messageY(const GfxRenderer& renderer) { return PanelMetrics::capped(300, renderer.getScreenHeight() / 2); }

inline void displayWithRefreshCycle(const GfxRenderer& renderer, int& pagesUntilFullRefresh) {
  const int freq = SETTINGS.getRefreshFrequency();
  if (freq == 0) {
    renderer.displayBuffer();
    return;
  }
  if (pagesUntilFullRefresh <= 1) {
    LOG_DBG("RCY", "displayWithRefreshCycle: HALF (counter=%d freq=%d)", pagesUntilFullRefresh, freq);
    renderer.displayBuffer(HalDisplay::HALF_REFRESH);
    pagesUntilFullRefresh = freq;
  } else {
    LOG_DBG("RCY", "displayWithRefreshCycle: fast (counter=%d freq=%d)", pagesUntilFullRefresh, freq);
    renderer.displayBuffer();
    pagesUntilFullRefresh--;
  }
}

// Resolve the refresh-cycle mode for the next page and advance the counter.
// Split out of triggerWithRefreshCycle() so callers that fire the refresh
// through a different mechanism (e.g. triggerDisplayAsync for the inline AA
// path) share the exact same cycle policy and logging.
inline HalDisplay::RefreshMode nextRefreshCycleMode(int& pagesUntilFullRefresh) {
  const int freq = SETTINGS.getRefreshFrequency();
  if (freq == 0) {
    return HalDisplay::FAST_REFRESH;
  }
  if (pagesUntilFullRefresh <= 1) {
    LOG_DBG("RCY", "triggerWithRefreshCycle: HALF (counter=%d freq=%d)", pagesUntilFullRefresh, freq);
    pagesUntilFullRefresh = freq;
    return HalDisplay::HALF_REFRESH;
  }
  LOG_DBG("RCY", "triggerWithRefreshCycle: fast (counter=%d freq=%d)", pagesUntilFullRefresh, freq);
  pagesUntilFullRefresh--;
  return HalDisplay::FAST_REFRESH;
}

// Non-blocking variant: trigger the display refresh and return immediately.
// completeDisplay() must be called later (on the same task) to wait for the
// waveform and do post-refresh SPI work.
inline void triggerWithRefreshCycle(const GfxRenderer& renderer, int& pagesUntilFullRefresh) {
  renderer.triggerDisplay(nextRefreshCycleMode(pagesUntilFullRefresh));
}

inline void enforceExitFullRefresh(const GfxRenderer& renderer) {
  // Reader exits can leave visible ghosting when the next screen is rendered with a fast LUT.
  // Schedule the next displayed screen to use a half refresh, rather than refreshing
  // the current reader screen as it closes.
  renderer.setNextDisplayRefreshMode(HalDisplay::HALF_REFRESH);
}

// The HALF a book's open armed for its first page (ActivityManager::armBookOpenRefresh, or main.cpp after a boot),
// held past the loading frames painted before that page: the "Indexing..." popups, a cold font load's "Loading font"
// popup, the XTC "Loading" screen. Any of them would spend it and leave the page a FAST diff away from the frame
// before it, and a popup still shows the screen the book was opened from (drawPopup() draws over the frame on screen),
// so a HALF on one cleans that screen up only for the page to land on it FAST. Within the scope they paint FAST; the
// HALF is armed again when it ends, for the page. EpubReaderActivity::buildSection moves it past the section's popup
// the same way (launchHalf). Every override armed before a reader starts is that HALF, so its mode is not carried.
class BookOpenRefreshHold {
 public:
  explicit BookOpenRefreshHold(const GfxRenderer& renderer)
      : renderer(renderer), held(renderer.hasRefreshOverridePending()) {
    if (held) renderer.clearRefreshOverride();
  }
  ~BookOpenRefreshHold() {
    if (held) renderer.setNextDisplayRefreshMode(HalDisplay::HALF_REFRESH);
  }
  BookOpenRefreshHold(const BookOpenRefreshHold&) = delete;
  BookOpenRefreshHold& operator=(const BookOpenRefreshHold&) = delete;

 private:
  const GfxRenderer& renderer;
  const bool held;
};

// What the HAL says about this panel and board, for IndexingPopupGate's decisions on how an "Indexing" popup ships.
inline IndexingPopupGate::Panel indexingPopupPanel(const GfxRenderer& renderer) {
  IndexingPopupGate::Panel p;
  p.asyncRefresh = renderer.supportsAsyncRefresh();
  p.cardOffPanelBus = !HalCapabilities::sdUsesSpi();
  // cppcheck-suppress knownConditionTrueFalse ; a constant of each board: false on a C3 build, true on the X4 Pro
  p.decodesThroughRefresh = HalCapabilities::decodesThroughRefresh();
  p.refreshLeavesBusToCard = renderer.refreshLeavesBusToCard();
  p.refreshHoldsFrame = renderer.asyncRefreshHoldsFrameBuffer();
  p.lendsDuringRefresh = renderer.lendsDuringRefresh();
  p.lendsPsramArena = renderer.lendsPsramArena();
  p.hasSecondaryBuffer = renderer.hasSecondaryBuffer();
  return p;
}

}  // namespace ReaderUtils
