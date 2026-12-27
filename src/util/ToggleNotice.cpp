#include "ToggleNotice.h"

#include <Arduino.h>
#include <GfxRenderer.h>
#include <Logging.h>

#include <cstdio>
#include <string>

#include "ToggleNoticeGate.h"
#include "activities/Activity.h"  // complete before ActivityManager.h, which holds activities by unique_ptr
#include "activities/ActivityManager.h"
#include "activities/RenderLock.h"
#include "components/UITheme.h"

namespace {

struct Pending {
  bool armed = false;
  StrId name = StrId::STR_ON;
  bool on = false;
  ToggleNoticeGate::Asked asked;
  // showMessage()'s: on the heap only while one waits.
  std::string message;
  ToggleNotice::Stays stays = ToggleNotice::Stays::Briefly;
  void (*onShown)() = nullptr;
};
Pending pending;

bool keepsItsPlace() { return pending.armed && pending.stays == ToggleNotice::Stays::MustBeSeen; }

void ask(const bool afterFrame) {
  pending.armed = true;
  pending.asked.untilPress = pending.stays != ToggleNotice::Stays::Briefly;
  pending.asked.mustBeSeen = pending.stays == ToggleNotice::Stays::MustBeSeen;
  pending.asked.atMs = millis();
  pending.asked.activityChanges = activityManager.activityChangeCount();
  pending.asked.renderPasses = activityManager.renderPassCount();
  pending.asked.afterFrame = afterFrame;
}

void forgetMessage() {
  std::string().swap(pending.message);
  pending.stays = ToggleNotice::Stays::Briefly;
  pending.onShown = nullptr;
}

// The message painted and not yet drawn over, and showMessage()'s text while it stays until a press.
bool onPanel = false;
ToggleNoticeGate::Shown shown;
std::string shownText;

uint32_t presses = 0;

// Over the frame on the panel, as a screenshot takes it (ScreenshotUtil::service): displayBuffer() ends in a swap, so
// the write buffer is two frames behind, and the reader may have its next page there. Where the frame is not known the
// notice still shows, over the write buffer as it stands: it answers a press. The caller holds the RenderLock.
void paintOverPanel(GfxRenderer& renderer, const char* text) {
  activityManager.ensureWriteBufferShowsPanel("Toggle notice");
  GUI.drawPopup(renderer, text, /*overlayDisplayedFrame=*/false);
}

// With the display's copy of the frame on the panel lent out, the screen draws the message into a page of its own.
// False where it cannot now after all: a later pass.
bool handToScreen(const char* text) {
  RenderLock lock;
  if (!activityManager.drawMessageInNextFrame(text)) return false;
  LOG_DBG("TGL", "Message handed to the screen, for its next frame");
  return true;
}

void takeDownWhenDue(GfxRenderer& renderer, const ToggleNoticeGate::Now& now) {
  switch (ToggleNoticeGate::clear(shown, now)) {
    case ToggleNoticeGate::Clear::Keep:
      return;
    case ToggleNoticeGate::Clear::Gone:
      onPanel = false;
      std::string().swap(shownText);
      return;
    case ToggleNoticeGate::Clear::Arrived: {
      RenderLock lock;  // a render pass asks onFrame()
      shown.awaitsFrame = false;
      shown.atMs = now.ms;
      shown.framePasses = now.framePasses;
      return;
    }
    case ToggleNoticeGate::Clear::Redraw: {
      onPanel = false;
      std::string().swap(shownText);
      // The screen's own frame takes it down: in a book the page on the panel drawn again, as a clock tick draws it
      // (a fast refresh, not billed to the ghosting budget), with its gray planes.
      {
        RenderLock lock;
        activityManager.owePanelFrame();
      }
      activityManager.requestUpdate();
      LOG_DBG("TGL", "Message taken down");
      return;
    }
    case ToggleNoticeGate::Clear::Repaint: {
      if (now.frameLent) {
        shown.awaitsFrame = handToScreen(shownText.c_str());
        return;
      }
      RenderLock lock;
      if (renderer.isRefreshPending()) return;
      paintOverPanel(renderer, shownText.c_str());
      // The count read before the lock, as for the first paint: a frame asked for meanwhile draws over it again.
      shown.framePasses = now.framePasses;
      LOG_DBG("TGL", "Message painted again over a frame no press asked for");
      return;
    }
  }
}

}  // namespace

namespace ToggleNotice {

void show(const StrId name, const bool on, const bool afterFrame) {
  if (keepsItsPlace()) return;
  forgetMessage();
  pending.name = name;
  pending.on = on;
  ask(afterFrame);
}

void notePress() { presses++; }

bool onFrame() {
  // Not `onPanel`: that ends when the take-down is asked for, and the message stays up until the frame that brings.
  return ToggleNoticeGate::onFrame(shown, activityManager.activityChangeCount(), activityManager.framePassCount());
}

void showMessage(const char* text, const Stays stays, const bool afterFrame, void (*onShown)()) {
  if (keepsItsPlace() && stays != Stays::MustBeSeen) return;
  pending.message = text;
  pending.stays = stays;
  pending.onShown = onShown;
  ask(afterFrame);
}

void service(GfxRenderer& renderer) {
  if (!pending.armed && !onPanel) return;
  ToggleNoticeGate::Now now;
  now.ms = millis();
  now.activityChanges = activityManager.activityChangeCount();
  now.renderPasses = activityManager.renderPassCount();
  now.busy = activityManager.busyReason(/*includeBackground=*/false, /*withPictures=*/false) != nullptr;
  // While the secondary buffer is lent out (a chapter build on the C3s) the frame on the panel cannot be put back in
  // the write buffer, and the box would go up on a stale frame (ActivityManager::showBusyIndicator()). Asked of an idle
  // screen only: the render task writes what it answers by.
  now.frameLent = !renderer.hasSecondaryBuffer();
  now.screenDraws = now.frameLent && !now.busy && activityManager.canDrawMessage();
  // After `busy`: a pass counts its frame before it ends, so an idle screen's last frame is in the count.
  now.framePasses = activityManager.framePassCount();
  now.presses = presses;

  // Nothing to paint: the message on the panel comes down when due. One still to paint goes first and replaces it.
  if (!pending.armed) {
    takeDownWhenDue(renderer, now);
    return;
  }

  const auto step = ToggleNoticeGate::step(pending.asked, now);
  switch (step) {
    case ToggleNoticeGate::Step::Wait:
      return;
    case ToggleNoticeGate::Step::Drop:
      pending.armed = false;
      forgetMessage();
      LOG_DBG("TGL", "Message not shown: the screen changed or stayed busy");
      return;
    case ToggleNoticeGate::Step::Hand:
    case ToggleNoticeGate::Step::Paint:
      break;
  }

  char text[96];
  const bool message = !pending.message.empty();
  if (!message) snprintf(text, sizeof(text), "%s: %s", I18N.get(pending.name), pending.on ? tr(STR_ON) : tr(STR_OFF));
  const char* const words = message ? pending.message.c_str() : text;
  const bool handed = step == ToggleNoticeGate::Step::Hand;
  if (handed && !handToScreen(words)) return;

  void (*onShown)() = nullptr;
  {
    RenderLock lock;
    // A refresh still uses the buffers: a later pass.
    if (!handed && renderer.isRefreshPending()) return;
    pending.armed = false;
    if (!handed) paintOverPanel(renderer, words);
    // Timed from the end of the refresh that put it up. The counts are the ones read before it: no render pass starts
    // while this holds the lock, so a frame asked for meanwhile counts as one that drew over the message.
    onPanel = true;
    shown.atMs = millis();
    shown.activityChanges = now.activityChanges;
    shown.framePasses = now.framePasses;
    shown.untilPress = pending.asked.untilPress;
    shown.presses = now.presses;
    shown.awaitsFrame = handed;
    onShown = pending.onShown;
    std::string().swap(shownText);
    if (shown.untilPress) {
      shownText.swap(pending.message);
      LOG_DBG("TGL", "Message shown, until a press");
    } else if (message) {
      LOG_DBG("TGL", "Message shown, briefly");
    } else {
      LOG_DBG("TGL", "Message shown (%s)", pending.on ? "on" : "off");
    }
    forgetMessage();
  }
  // Outside the lock: it may write (the sleep join's notice clears its NVS flag).
  if (onShown != nullptr) onShown();
}

}  // namespace ToggleNotice
