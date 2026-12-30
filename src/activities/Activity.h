#pragma once
#include <HalBlePool.h>  // CP_BLE_FRAMEBUFFER_POOL
#include <Logging.h>

#include <cassert>
#include <memory>
#include <string>
#include <utility>

#include "ActivityManager.h"  // for using the ActivityManager singleton
#include "ActivityResult.h"
#include "ButtonEventManager.h"
#include "DarkMode.h"
#include "GfxRenderer.h"
#include "ListRowTap.h"
#include "LongPressSpot.h"
#include "MappedInputManager.h"
#include "RenderLock.h"
#include "ScreenMemory.h"
#include "SerialTestApi.h"  // SERIAL_TEST_API
#include "TouchUi.h"        // CP_TOUCH_UI
#include "util/ScreenshotInfo.h"

class Activity : public ScreenMemory {
  friend class ActivityManager;

 protected:
  std::string name;
  GfxRenderer& renderer;
  MappedInputManager& mappedInput;
  ButtonEventManager& buttonEvents;

  ActivityResultHandler resultHandler;
  ActivityResult result;
  ListRowTap::ActivationState listTapActivation;
  // A sheet over the screen it was opened from (the light drawer, a confirmation, Quick Overrides, the dictionary's
  // word select), set in its constructor. Opening one is not a refresh checkpoint, so it never pays an owed clean;
  // closing it returns to the screen below, which does (RefreshPolicy.h). A field, not a virtual like
  // overlaysScreenBelow(): it is needed on every board, where that one is compiled out with the touch layer and steers
  // only the touch gate.
  bool opensAsOverlay_ = false;

 private:
  // Set by ActivityManager when releaseBuriedState() dropped something: this activity can not be
  // drawn again, so the manager reboots to Settings rather than resume it.
  bool buriedStateReleased = false;

 public:
  enum class ListPageDirection : uint8_t { Back, Forward };

  // Out of line, with the destructor: every activity's constructor and destructor would otherwise carry the member
  // set-up and tear-down below inline (a name, a result handler, a result variant), twice over, as the complete- and
  // base-object variants.
  explicit Activity(std::string name, GfxRenderer& renderer, MappedInputManager& mappedInput);
  virtual ~Activity();
  const std::string& getName() const { return name; }
  virtual void onEnter();
  virtual void onExit();
  // What onEnter() is about to take from the heap, where that is more than a little and its size is known before: rows,
  // labels. The manager asks before it opens the screen, with the one below or before it still there, and one without
  // room does not open (ScreenMemory).
  [[nodiscard]] virtual HeapNeed heapToEnter() const { return {}; }
  virtual void loop() {}

  virtual void render(RenderLock&&) {}

  // If immediate is true, the update will be triggered immediately.
  // Otherwise, it will be deferred until the end of the current loop iteration.
  virtual void requestUpdate(bool immediate = false);

  // Request an immediate render and block until it completes.
  virtual void requestUpdateAndWait();

  // True when another render has already been queued while this one is still running.
  // See ActivityManager::isUpdateSuperseded() for the contract — advisory only, and
  // meant to be read from render() as late as possible.
  bool isUpdateSuperseded() const;

  virtual bool skipLoopDelay() { return false; }
  // preventAutoSleep() means "busy": it holds off the sleep timeout AND keeps the CPU at full
  // speed, because main.cpp treats it as user activity. keepAwake() is the idle counterpart:
  // the device must not time out to sleep, but nothing is running between events, so the idle
  // governor may still downclock and light-sleep (e.g. reader auto page turn, issue #293).
  virtual bool preventAutoSleep() { return false; }
  virtual bool keepAwake() { return false; }
  // True while the activity has handed the raw SD card to something outside the
  // firmware (USB Drive). The filesystem is unmounted for the duration, so both
  // main.cpp's loop and ActivityManager's stand down: no screenshots, no sleep,
  // no button shortcuts, no navigation. Such an activity leaves by rebooting,
  // never by transitioning — a transition would let filesystem users back in
  // while the host still owns the sectors.
  virtual bool requiresExclusiveStorageLoop() const { return false; }
  virtual bool isReaderActivity() const { return false; }
  bool opensAsOverlay() const { return opensAsOverlay_; }
  // The reader's page controls take the input while this screen is on top: the reader actions set on buttons and
  // gestures come here (ActivityManager::currentIsReaderActivity()). The EPUB reader answers false while its bars are
  // open over the page and it draws them itself: they take the keys and the touch, as a screen pushed over it would.
  virtual bool takesReaderControls() const { return isReaderActivity(); }
#if CP_TOUCH_UI
  // A sheet over the screen it was opened from, which it leaves standing: part of that screen rather than a screen of
  // its own. Over the reader it takes touch as the reader does, with Touch Navigation off too
  // (ActivityManager::readerOrItsOverlayOnTop(), TouchGate::readerOwnsScreen()). The light drawer. Compiled out with
  // the touch layer: it only steers the touch gate, and a virtual is a slot in every activity's vtable (~380 B on the
  // C3).
  virtual bool overlaysScreenBelow() const { return false; }
  // An inward swipe from the left edge backs out of this screen, as Back does (ActivityManager::dispatchEdgeSwipeBack).
  // Off for a screen whose own controls follow a finger sideways (a slider, the keyboard), whose sideways swipes mean
  // something of their own (Home's carousel), or which takes the reader's controls (those turn pages).
  virtual bool backsOutOnEdgeSwipe() const { return true; }
  // BTN_CYCLE_ORIENTATION turns the page this screen shows: the light drawer offers the button only then.
  virtual bool canRotatePage() const { return false; }
#endif
  // The panel's polarity this screen goes out in under Dark Mode (DarkMode::invertsOutput): inverted with the setting,
  // unless it shows a picture of its own or the frame already on screen. ActivityManager sets the panel from it before
  // the screen's onEnter() and at every render pass.
  virtual DarkMode::ScreenPolarity outputPolarity() const { return DarkMode::ScreenPolarity::FollowDarkMode; }
  // This screen's Left and Right buttons and left/right swipe zones mean the opposite of their labels (a right-to-left
  // book under Follow Book): main.cpp reverses the directional page actions configured on them. Asked of the top
  // activity only.
  virtual bool mirrorsLeftRight() const { return false; }
  // Draws book text (titles, authors, file names, chapter names) and only black and white: outside the reader, the
  // last book's font is open read-only behind the UI faces while it is current (syncUiBookFonts), so a script they lack
  // draws; and its passes draw first-sight glyphs in the lent secondary framebuffer (lendFramebufferForGlyphs).
  virtual bool drawsBookText() const { return false; }
  virtual bool usesWifi() const { return false; }

  // What a tap on the row at `index` should do, moving this screen's selection if it lands on a
  // new row. See ListRowTap.h for the rule; most implementations are one call to
  // ListRowTap::apply().
  //
  // `Selected` means the highlight moved; the dispatcher applies the user's tap preference and
  // either repaints or arms the row for a second tap. `Activate` means the tapped row was already
  // selected; it still requires a preceding tap in two-step mode because keyboard focus is not
  // touch confirmation. Activation synthesizes Confirm so a tap runs the SAME handler the button
  // does rather than a second copy that can drift.
  //
  // Screens whose list is not a plain recorded row band -- Home's covers and menu, RecentBooks'
  // cover grid -- consume the tap in their own loop() instead and leave this alone. They follow
  // the same two-step rule there.
  virtual ListRowTap::Result selectListRow(int /*index*/) { return ListRowTap::Result::Rejected; }

  // Handle a touch page gesture without translating it into a physical button. Activities whose
  // Left/Right buttons mean something other than list paging override this boundary.
  virtual bool pageList(ListPageDirection /*direction*/) { return false; }

  // Return true while this activity owns the raw serial input stream (e.g. the
  // USB serial file-transfer activity reading a binary protocol). When true,
  // main.cpp's line-based `CMD:` handler skips reading logSerial so it can't
  // steal bytes from the activity's byte stream. Default: false.
  virtual bool ownsSerialInput() const { return false; }

  // Something is about to draw over the frame on the panel, or take it, outside the render flow: the light drawer, the
  // busy indicator, a toggle notice, a screenshot, a lend that seeds the secondary from the write buffer. Put that
  // frame in the write buffer and return true, or return false and leave it to the display's own copy, which
  // ActivityManager::ensureWriteBufferShowsPanel() takes next where the display knows it. Override where the write
  // buffer can hold something of the screen's own that the copy would overwrite unseen (the EPUB reader's pre-rendered
  // next page). Called by the manager on the loop task under the render lock, never from the screen's own code, so it
  // never runs in the middle of a change the screen is making. Default: false.
  virtual bool redrawVisibleFrame() { return false; }

  // A toggle notice while the display's copy of the frame on the panel is lent out, so that nothing can be painted over
  // it: whether the screen, idle now, could draw `text` into a frame of its own, and the call that has it do so in its
  // next one, once. False from the second leaves the notice waiting. The EPUB reader does, for a page a running chapter
  // build has laid out. Loop task; the second under the render lock.
  virtual bool canDrawMessage() const { return false; }
  virtual bool drawMessageInNextFrame(const char* /*text*/) { return false; }

  // Something drawn over this screen from outside its render is to come off: the render pass asked for next must put
  // the screen on the panel again, though nothing in it has changed. Only for a screen whose passes draw what is new
  // alone. Loop task, under the render lock.
  virtual void owePanelFrame() {}

  // What a card screenshot of this screen is named after: the readers give the open book's title, chapter, page and
  // progress (screenshot_name::build); every other screen keeps the plain screenshot-<millis>.bmp. Called on the loop
  // task under the render lock. Ported from crosspoint-reader PR #1589 (Jon Stieglitz).
  virtual ScreenshotInfo screenshotInfo() const { return {}; }

  // Appends what a test script needs to know about this activity's state to `out`, as
  // space-separated key=value pairs, for the serial CMD:STATE. Called under the render lock.
  // Write each pair with SerialCommandGrammar::appendField(), which quotes a value with spaces.
  // Default: nothing beyond the activity's name, which the caller already writes.
  virtual void appendDebugState(std::string& /*out*/) const {}

  // For ActivityManager::busyReason(), which toggle notices, the serial CMD:IDLE and the C3's Bluetooth LE radio ask.
  // Called from the loop task WITHOUT the render lock, as hasPendingBackgroundWork() below; an activity that must lock
  // to answer should Try and report busy when it cannot.
  //
  // True while what is on screen is about to change without input: the reader's page still being
  // built, a page turn on its way to the panel. CMD:IDLE:SCREEN waits for it, and so do the radio before it takes the
  // secondary framebuffer back for its heap after a build (BleRadioPolicy::poolReady), and a notice, which the page
  // would draw over as soon as it is up. `withPictures` false: a page that is up counts, though its pictures are still
  // to come (once a chapter's build is done, which can be long).
  virtual bool hasPendingScreenWork(bool /*withPictures*/) { return false; }
#if SERIAL_TEST_API
  // For the serial CMD:IDLE (SerialTestApi).
  // True while work the screen does on its own is running or about to start: a look-ahead section
  // build, a cover decode. A full CMD:IDLE waits for it too. Not skipLoopDelay(): the transfer
  // screens hold that for their whole life.
  virtual bool hasPendingBackgroundWork() { return false; }
  // For the serial CMD:PAGE: hands the page on screen to SerialTestApi::sendPage() and returns nullptr, or returns
  // why it could not ("no page"; "busy" while it may still change on its own; "no memory" when sendPage() found no
  // block for its scratch). Called on the loop task under RenderLock(ExclusiveActivityAccess). Only the EPUB reader
  // has a page.
  virtual const char* sendPageOnScreen() { return "not in the reader"; }
#endif

  // Called while this activity is buried on the stack, before a download that needs the heap in
  // one piece (releaseMemoryForDownload()). Drop what the activity built only to draw itself, such
  // as row lists and labels; the object must stay valid to destroy. Return true if anything was
  // dropped: the activity can then not be shown again, so ActivityManager reboots to Settings
  // rather than resume it. Every caller of the release reboots on exit anyway; that is the net.
  virtual bool releaseBuriedState() { return false; }

  // True when transitions INTO or OUT OF this activity must not paint a busy indicator. Checked
  // on both ends, because the reasons run both directions:
  //
  //  - Sleep and the frontlight drawer paint by COMPOSITING onto whatever the write framebuffer
  //    already holds. An indicator syncs the displayed frame into that buffer and swaps, so it
  //    changes the very thing they are about to composite onto -- the sleep cover then appears
  //    over the previous screen plus the indicator.
  //  - Boot already shows a splash, so marking the hand-off to Home paints over it for nothing.
  //  - Leaving a lightweight overlay is fast by construction; there is no wait to acknowledge.
  virtual bool suppressesBusyIndicator() const { return false; }

  // Return true to suppress the minute-tick requestUpdate() from ActivityManager when nothing
  // status-bar-relevant has changed since the last render. Skipping avoids a no-op page render
  // followed by a no-diff e-ink refresh, which on X3 panels accumulates visible speckle.
  virtual bool shouldSkipPeriodicUpdate() const { return false; }

  // The clock's minute turned: ActivityManager::loop() asks once a minute while the clock is set, on
  // the loop task with no lock held. True when this screen shows the time apart from the header and
  // status-bar clocks Use Clock switches (Home's Clock widget), or shows something the minute just
  // changed (the day Home's calendar shows): the tick then redraws it whatever Use Clock says, still
  // through shouldSkipPeriodicUpdate() (MinuteTick). A screen may bring that state up to date here,
  // under RenderLock. Default: nothing of its own, so only Use Clock asks for the tick.
  virtual bool onClockMinute() { return false; }

  // Called by ActivityManager when a globally-configured button action targets the
  // current activity. Override in reader activities to handle reader-specific actions.
  // Non-reader activities can ignore this (default is no-op).
  // `pagesTurnedAhead`: for the ten-page jumps, the pages the same press's Short already turned
  // (ButtonEventManager::shortGoesAheadOfDouble(): the Short does not wait for the Double); jump the
  // rest. 0 for every other action and every other press.
  virtual void onButtonAction(CrossPointSettings::BUTTON_ACTION, uint8_t /*pagesTurnedAhead*/) {}

  // Whether a reader-scoped `action` configured on `button` comes here through onButtonAction()
  // although this is not the reader. Off that screen the press normally falls through raw, so the
  // screen's own use of the button wins (see main.cpp) -- which leaves a button it has no use for
  // doing nothing. A paginated screen opened from the reader opts in for the page turns on such a
  // button, so a Power button set to turn pages turns its pages too.
  // Every Confirm press means something on this screen, so a double or long press stays with it
  // whatever action the button is bound to. Two quick presses on a key type a letter twice, and a
  // global Back bound there threw away the text in hand.
  virtual bool keepsConfirmGestures() const { return false; }
  virtual bool takesButtonAction(CrossPointSettings::BUTTON_ACTION, MappedInputManager::Button) const { return false; }
#if CP_TOUCH_UI
  // Every contact on this screen is its own: while it is on top the bound gestures (main.cpp, GestureEventManager) do
  // not run. For a screen whose controls follow a finger, where a drag along a slider would otherwise also be the swipe
  // a gesture is bound to, and a hold on a control in a corner the corner's action. Compiled out with the touch layer,
  // as overlaysScreenBelow() is.
  virtual bool keepsTouchContacts() const { return false; }
  // What a long press at (x, y), logical pixels in the held orientation, lands on (LongPressSpot.h): a link the screen
  // follows itself, a word the "Long tap on text" binding acts on, or neither, and the long-tap zone answers. The
  // CORNERS go first whatever this says, being places a reader has to mean. Asked only in the reader.
  virtual LongPressSpot longPressSpotAt(int /*x*/, int /*y*/) { return LongPressSpot::Zone; }
  // A reader action from a gesture bound to a point of the page ("Long tap on text"), with that point. The default
  // drops the point.
  virtual void onButtonActionAt(const CrossPointSettings::BUTTON_ACTION action, int /*x*/, int /*y*/) {
    onButtonAction(action, 0);
  }
#endif

  // A manual force refresh (a button or gesture bound to Force Refresh) while this activity is on
  // top. Return true when the activity repaints itself in `mode`; false lets main.cpp re-flush the
  // displayed frame as it stands. Override when that frame is more than the B/W buffer -- an
  // anti-aliased or grayscale page, whose gray planes a raw flush would strip -- or when the write
  // buffer may hold something other than the screen, such as the reader's pre-rendered next page.
  // Ported from crosspoint-reader PR #2683 ("fix: restore antialiasing after manual refresh",
  // @thiagokokada): the hook and the raw-flush fallback are theirs; the mode parameter (for the
  // separate HALF and FAST actions) and the per-reader overrides are ours.
  virtual bool handleForcedRefresh(HalDisplay::RefreshMode /*mode*/) { return false; }

  // Start a new activity without destroying the current one
  // Note: requestUpdate() will be invoked automatically once resultHandler finishes
  //
  // An empty `activity`, one the heap had no room for (ScreenMemory), counts as a screen that was left at once:
  // `resultHandler` gets a cancelled result without data.
  //
  // Virtual because a suspended activity keeps whatever it was holding: the stack keeps this
  // object alive but stops calling loop(), so any background work it owns freezes in place
  // without releasing its resources. An activity that lends out a shared resource must hand it
  // back here — see EpubReaderActivity, whose look-ahead build borrows the display's secondary
  // framebuffer and silently degraded every refresh the child activity drew.
  virtual void startActivityForResult(std::unique_ptr<Activity>&& activity, ActivityResultHandler resultHandler);

  // Set the result to be passed back to the previous activity when this activity finishes
  void setResult(ActivityResult&& result);

  // Finish this activity and return to the previous one on the stack (if any)
  void finish();

  // Convenience method to facilitate API transition to ActivityManager
  // TODO: remove this in near future
  void onGoHome();
};
