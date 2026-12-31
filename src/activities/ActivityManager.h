#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <atomic>
#include <cassert>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "ButtonEventManager.h"
#include "CrossPointSettings.h"
#include "GfxRenderer.h"
#include "LongPressSpot.h"
#include "MappedInputManager.h"
#include "SerialTestApi.h"  // SERIAL_TEST_API
#include "TouchUi.h"
#include "activities/ActivityResult.h"
#include "activities/MinuteTick.h"
#include "activities/browser/OpdsBackTo.h"
#include "activities/home/LibraryTab.h"
#include "activities/network/NetworkMode.h"
#include "util/ScreenshotInfo.h"

struct ActivityResult;
class Activity;                       // forward declaration
class RenderLock;                     // forward declaration
enum class HomeMenuAction : uint8_t;  // activities/home/HomeMenu.h

// Where a "child" activity (launched via one of the replaceWith* helpers) should route
// control when it exits successfully. See ActivityManager::returnFromChild().
// Library carries the tab in ReturnHint::selectIndex, and an open author's hash in selectionContext.
// AllFiles is the file browser opened from Settings on every file of the card: it comes back as
// itself, so the images and other files it lists do not vanish on the way back from the viewer.
enum class ReturnTo : uint8_t { Home, Library, AllFiles, GlobalBookmarks };

// Minimal state the returning parent needs to restore its previous view (directory,
// focused item, list index, or bookmark selection). Kept as a plain struct stored by
// value on the ActivityManager — single instance, overwritten per transition, no heap
// churn beyond the small strings.
struct ReturnHint {
  ReturnTo target = ReturnTo::Home;
  std::string path;              // FileBrowser directory to restore
  std::string selectName;        // item to re-focus in a list (file name, book title)
  int selectIndex = -1;          // e.g. the Home carousel's index
  std::string selectionContext;  // optional activity-specific restore key
  int selectBookmarkIndex = -1;  // optional bookmark index for GlobalBookmarks
};

/**
 * ActivityManager
 *
 * This mirrors the same concept of Activity in Android, where an activity represents a single screen of the UI. The
 * manager is responsible for launching activities, and ensuring that only one activity is active at a time.
 *
 * It also provides a stack mechanism to allow activities to launch sub-activities and get back the results when the
 * sub-activity is done. For example, the WebServer activity can launch a WifiSelect activity to let the user choose a
 * wifi network, and get back the selected network when the user is done.
 *
 * Main differences from Android's ActivityManager:
 * - No onPause/onResume, since we don't have a concept of background activities
 * - onActivityResult is implemented via a callback instead of a separate method, for simplicity
 */
class ActivityManager {
  friend class RenderLock;

 protected:
  GfxRenderer& renderer;
  MappedInputManager& mappedInput;
  ButtonEventManager& buttonEvents;
  std::vector<std::unique_ptr<Activity>> stackActivities;
  std::unique_ptr<Activity> currentActivity;

  bool sleepTransition = false;

  std::atomic<bool> activityUsesWifi{false};
  void refreshWifiActivityFlag();

  void exitActivity(const RenderLock& lock);
  // Hands `result` to the handler of the screen that is back on top, and has it drawn. Without the render lock.
  void resumeWith(const ActivityResult& result);

  // Pending activity to be launched on next loop iteration
  std::unique_ptr<Activity> pendingActivity;
  enum class PendingAction {
    None,
    Push,
    Pop,
    Replace,
    Refused,  // a push the heap had no room for: its result handler is still to hear of it
  };
  PendingAction pendingAction = PendingAction::None;

  // Task to render and display the activity
  TaskHandle_t renderTaskHandle = nullptr;
  static void renderTaskTrampoline(void* param);
  [[noreturn]] virtual void renderTaskLoop();

  // Set by requestUpdateAndWait(); read and cleared by the render task after render completes.
  // Note: only one waiting task is supported at a time
  TaskHandle_t waitingTaskHandle = nullptr;

  // Mutex to protect rendering operations from race conditions
  // Must only be used via RenderLock
  SemaphoreHandle_t renderingMutex = nullptr;

  // True while the render task is inside currentActivity->render(). Set and cleared by the
  // render task WHILE HOLDING renderingMutex, which is what makes it usable as a lifetime
  // guard: a task that holds the mutex and reads this false knows no pass can start until it
  // releases, because starting one requires the same mutex.
  //
  // It exists because holding renderingMutex is not sufficient to prove the render task is
  // done with the activity — render() drops the mutex mid-pass (see the comment on
  // RenderLock(ExclusiveActivityAccess)) and then keeps using the object. Destroying the
  // activity in that window is a use-after-free, so every transition that can destroy
  // currentActivity acquires its lock through that constructor.
  std::atomic<bool> renderPassActive{false};

  // Counts every change of currentActivity (push, pop, replace, first launch). The serial test
  // interface stamps what it observes on screen with it, so a popup or a highlighted row noted
  // on one screen is never reported for the next. Written on the loop task, read from any.
  std::atomic<uint32_t> activityChanges{0};
  // Every change of currentActivity also sets the panel's polarity for it, before its onEnter() draws anything, and
  // marks a refresh checkpoint unless it opens an overlay (noteRefreshCheckpoint()).
  void noteActivityChanged() {
    activityChanges.fetch_add(1, std::memory_order_relaxed);
    applyOutputPolarity();
    noteRefreshCheckpoint();
  }
  // The first frame of the screen now on top may pay an owed clean (RefreshPolicy.h), unless the screen is an overlay
  // opening (Activity::opensAsOverlay()). Marked on the loop task before onEnter(), whose frame may be the first. The
  // readers' pages weigh one page each instead of being weighed.
  void noteRefreshCheckpoint();
  // The last book's fonts open behind the UI faces while the current activity draws book text (syncUiBookFonts).
  void syncBookFonts();
  // Counts render passes as they start. A popup drawn in one pass (or between two) is gone once the
  // next pass has redrawn the screen, which is how the serial CMD:STATE tells a popup on screen
  // from one that was.
  std::atomic<uint32_t> renderPassesStarted{0};
  // Counts those that put a frame on the panel, as they end. The reader has some that do not: the next page drawn
  // ahead into the write buffer, which leaves a message on the panel (ToggleNoticeGate).
  std::atomic<uint32_t> framePasses{0};
  // millis() of the last user activity, as main.cpp's idle governor stamps it (noteUserActivity).
  unsigned long lastUserActivityMs_ = 0;

  // Whether to trigger a render after the current loop()
  // This variable must only be set by the main loop, to avoid race conditions
  volatile bool requestedUpdate = false;
  // Whether that render draws only the minute tick: every update request but the tick's clears it.
  MinuteTick::ClockOnlyFrame clockOnlyFrame;

  // Set when something earlier in THIS loop() tick has already put the displayed frame in the
  // write framebuffer, so a later partial paint must not sync over it. Cleared at the top of
  // every tick. See the "Re-syncing the write buffer" pitfall in docs/activity-manager.md.
  bool framebufferPreparedThisTick = false;
#if CP_TOUCH_UI
  // requestLightPanel() was called; served, or dropped, by the next dispatchLightPanelGesture().
  bool lightPanelRequested = false;
  // What the light drawer closed for, where main.cpp carries it out; taken by takeDrawerAction().
  CrossPointSettings::BUTTON_ACTION drawerAction = CrossPointSettings::BTN_DEFAULT;
  // One of the light drawer's last row, on the screen that was below it: called once that is the current one again.
  void runLightDrawerAction(LightDrawerResult::Action action);
#endif

  // The clean first page a book the user opens starts on. See openBook().
  void armBookOpenRefresh(const std::string& path) const;

  // When true, input events are consumed (discarded) until all buttons are released
  // and no press/release events remain.  Armed automatically on activity transitions
  // (push / pop / replace) so that the button used to leave one activity cannot bleed
  // into the next one.
  bool drainInput = false;

  // Where returnFromChild() should route to. Set by replaceWith*() helpers and
  // preserved across plain goTo*() chains so a chained navigation flow can still
  // restore its original parent state. Cleared only by returnFromChild() or by
  // explicit goHome()/replaceWith*() calls, not by ordinary goTo*() transitions.
  // Relevant symbols: ReturnHint, returnHint, hasReturnHint, returnFromChild(),
  // goHome(), goTo*(), replaceWith*().
  ReturnHint returnHint;
  bool hasReturnHint = false;

 public:
  // Dark Mode: sets the panel's polarity for the screen on top (DarkMode::invertsOutput). Every activity change and
  // every render pass does, so a change of the setting lands on the next frame; boot does before its first paint.
  // Under RenderLock, or before anything renders: a refresh in flight is drained first.
  void applyOutputPolarity();

  explicit ActivityManager(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : renderer(renderer), mappedInput(mappedInput), buttonEvents(globalButtonEvents()) {
    stackActivities.reserve(10);
  }
  ~ActivityManager() { assert(false); /* should never be called */ };

  void begin();
  void loop();

  // Will replace currentActivity and drop all activities on stack. False for an empty `newActivity`, one the heap had
  // no room for (ScreenMemory): the screen stays. One with nothing to show, only on the way to the new one, asks and
  // leaves.
  bool replaceActivity(std::unique_ptr<Activity>&& newActivity);

  // goTo... functions are convenient wrapper for replaceActivity()
  // File Transfer, its menu opening on `selected`'s row.
  void goToFileTransfer(NetworkMode selected = NetworkMode::JOIN_NETWORK);
  void goToSerialTransfer();       // direct entry (also used by the boot-into-transfer path)
  void goToUsbDrive();             // no-op logging an error on boards without FREEINK_CAP_USB_MSC
  void goToSettings(int tab = 0);  // tab: SettingsActivity's category slot (0 = Display)
  void goToClockSettings();
  void goToKOReaderSettings();
  // Sync Time from a key or gesture bound to it (BTN_SYNC_TIME), in place of the screen in front, whose heap the join
  // needs on the C3s. Leaving it leads to the open book when it was asked for in one, otherwise Home. Does nothing
  // where a Wi-Fi screen is open, whose session it would end, or over the keyboard, whose text it would lose.
  void goToSyncTime();
  // The Bluetooth Remote screen over the screen in front, which Back returns to: for the toggle action, which opens it
  // on its search (`search`) when switching on finds no remote saved. A no-op where no BLE host is linked.
  void openBleRemote(bool search);
  // The Library on `tab`: Books in `path` (the root when empty); `focusName` selected; on Authors,
  // `author` (a hash) open.
  void goToLibrary(LibraryTab tab, std::string path = {}, std::string focusName = {},
                   std::optional<uint32_t> author = std::nullopt);
  void goToGlobalBookmarks();
  void goToGlobalBookmarks(ReturnHint hint);
  // The OPDS catalog, or the server picker first when more than one server is configured. Opened
  // from File Transfer, so Back returns there.
  void goToBrowser();
  // The same, searching `query` on arrival: a finished book's "more by this author". Back goes Home.
  void goToBrowserWithSearch(std::string query);
  // Opens a book the user picked: the finished-book screen's next book, CMD:ACT:READER. Its first
  // page is painted with a HALF instead of a FAST diff over the screen it was opened from, as
  // replaceWithReader() does for the lists. goToReader() arms nothing: it is the reader's own
  // resume, after a boot (main.cpp sets that refresh) or back into the book after a KOReader sync.
  void openBook(std::string path);
  void goToReader(std::string path);
  // False when it did not open (replaceActivity()).
  bool goToKOReaderSync();
  // fromTimeout=true marks this as an auto-sleep (used to gate Quick Resume on Timeout). powersOff: the battery is cut
  // off behind the sleep screen, which then says so.
  void goToSleep(bool fromTimeout = false, bool powersOff = false);
  // Closes every open screen, so that each saves its state, and opens no other: the caller restarts the device next.
  void closeForRestart();
  void goToBoot();
  void goToFullScreenMessage(std::string message, EpdFontFamily::Style style = EpdFontFamily::REGULAR);
  void goToFlashLayoutNotice();  // the emergency-mode notice (FlashLayoutNotice); it goes Home when read
  void goToUpdateUndone();       // an update gave way to this firmware (UpdateTrial.h); it goes Home when read
  void goToWeather();
  void goToReadingStats();
  void goToHomeMore();
  // Opens a home screen entry (see HomeMenu.h). A plain goTo*(), so the caller's ReturnHint survives.
  void goToHomeMenuAction(HomeMenuAction action);
  void goHome(std::string focusBookPath = {}, int focusSelectorIndex = -1);

  // Replace-with-hint helpers: destroy the current activity before launching the new
  // one (freeing its memory) and record where to route control when the new activity
  // exits. Consumed by returnFromChild(). replaceWithReader() opens the book as openBook() does.
  void replaceWithReader(std::string path, ReturnHint hint);

  // Called by a "child" activity on successful exit. Consults the stored ReturnHint,
  // clears it, and dispatches to the corresponding parent with restoration args. If
  // no hint is set, defaults to goHome().
  void returnFromChild();

  // Record a ReturnHint before calling any plain goTo*() helper. Allows an activity
  // (e.g. Home) to declare "when this flow ends, come back here with this state" for
  // transitions where we don't want a dedicated replaceWith*() wrapper.
  // Cleared by returnFromChild() or by an explicit goHome()/replaceWith*() call.
  void setReturnHint(ReturnHint hint) {
    returnHint = std::move(hint);
    hasReturnHint = true;
  }
  void clearReturnHint() {
    returnHint = {};
    hasReturnHint = false;
  }

  // This will move current activity to stack instead of deleting it. An empty one: see startActivityForResult().
  void pushActivity(std::unique_ptr<Activity>&& activity);

  // Remove the currentActivity, returning the last one on stack
  // Note: if popActivity() on last activity on the stack, we will goHome()
  void popActivity();

  // Asks every activity buried on the stack to drop what it built only to draw itself
  // (Activity::releaseBuriedState()), for a download that needs the heap in one piece. A pop that
  // would resume one that dropped something reboots to Settings instead; the activities above it,
  // the caller's own children included, pop as usual. Returns how many dropped something.
  int releaseBuriedActivityState();

  // An activity on the stack, current or buried under a child, holds the radio.
  bool wifiActivityOnStack() const { return activityUsesWifi.load(std::memory_order_relaxed); }
  // Loop task only: whether the current activity has one below it for finish() to go back to. False for a screen
  // opened by replace (replaceActivity() drops the stack), whose finish() goes Home.
  bool hasActivityBelow() const { return !stackActivities.empty(); }

  bool inSleepTransition() const { return sleepTransition; }

  bool preventAutoSleep() const;
  bool keepAwake() const;
  // True while the current activity owns the raw SD card (USB Drive). main.cpp
  // consults this to suspend its own loop work — see Activity::requiresExclusiveStorageLoop().
  bool requiresExclusiveStorageLoop() const;
  // True while a reader is anywhere on the stack -- including under its own menu or TOC.
  bool isReaderActivity() const;
  // True while a reader is the activity on top, its bars open or not, or an overlay pulled over it is
  // (Activity::overlaysScreenBelow(): the light drawer); false under its menu, TOC or dictionary. What the touch gate
  // counts as the reader (TouchGate.h).
  bool readerOrItsOverlayOnTop() const;
  // The light drawer is on top, over any screen (Activity::overlaysScreenBelow()): it keeps touch under Touch Lock.
  bool overlayOnTop() const;
  // True only while the reader itself is on top: the one case every configured reader action is
  // delivered (see currentTakesButtonAction()). A list opened from the reader answers false here
  // but true above. witchling-reader commit babb8050 (syfq91, isCurrentReaderActivity()) made the
  // same split ten days earlier, for the bug syfq91 then reported here as issue #350.
  // False too while the reader's own bars take the input (Activity::takesReaderControls()).
  bool currentIsReaderActivity() const;
  // The activity on top reverses Left/Right (Activity::mirrorsLeftRight()).
  bool currentMirrorsLeftRight() const;
  // The activity on top keeps every contact from the bound gestures (Activity::keepsTouchContacts()). Without the touch
  // layer there are none: inline false, so the C3 builds lose nothing to it. cppcheck, which reads one board's build,
  // sees only the declaration and checks both sides of main.cpp's condition (as HalCapabilities' predicates do).
#if CP_TOUCH_UI || defined(CPPCHECK_ANALYSIS)
  bool currentKeepsTouchContacts() const;
  // What a long press at (x, y) lands on, for the activity on top (Activity::longPressSpotAt()).
  LongPressSpot currentLongPressSpotAt(int x, int y) const;
#else
  bool currentKeepsTouchContacts() const { return false; }
  LongPressSpot currentLongPressSpotAt(int, int) const { return LongPressSpot::Zone; }
#endif
  bool skipLoopDelay() const;

  // True while the current activity owns the raw serial input stream (see
  // Activity::ownsSerialInput()). main.cpp consults this to suppress its
  // line-based `CMD:` serial reader so it doesn't steal protocol bytes.
  bool currentOwnsSerialInput() const;

  // Before a draw over the frame on the panel, or a capture of it, from outside the screen's render: puts that frame in
  // the write buffer. The current screen first (Activity::redrawVisibleFrame), then the display's copy where it knows
  // which frame is on the panel (GfxRenderer::restoreDisplayedFrame). False when neither could: the write buffer is
  // left as it is, and the caller draws over it knowing that, or not at all. `what` names the caller in the log. Under
  // the render lock.
  bool ensureWriteBufferShowsPanel(const char* what);

  // The current activity's Activity::canDrawMessage(), drawMessageInNextFrame() and owePanelFrame(): a toggle notice
  // that the screen draws itself, and one that is to come off.
  bool canDrawMessage() const;
  bool drawMessageInNextFrame(const char* text);
  void owePanelFrame();

  // The current activity's ScreenshotInfo (Activity::screenshotInfo); empty with no activity.
  ScreenshotInfo screenshotInfo() const;

  // For the serial CMD:STATE: "activity=<name> stack=<bottom>,...,<top>" plus the current
  // activity's own key=value pairs (Activity::appendDebugState). Call under the render lock.
  void describeState(std::string& out) const;

  // For the serial test interface (SerialTestApi): see activityChanges.
  uint32_t activityChangeCount() const { return activityChanges.load(std::memory_order_relaxed); }
  uint32_t renderPassCount() const { return renderPassesStarted.load(std::memory_order_relaxed); }
  uint32_t framePassCount() const { return framePasses.load(std::memory_order_relaxed); }
  // The last user activity: a press or release, a held key, a touch, a serial command, what main.cpp's
  // idle governor counts as such (its lastActivityTime). Loop task only, written and read there: a
  // screen's shouldSkipPeriodicUpdate() asks how long the device has been left alone.
  void noteUserActivity(const unsigned long ms) { lastUserActivityMs_ = ms; }
  unsigned long lastUserActivityMs() const { return lastUserActivityMs_; }
  // The name of the activity on top, or "none". Loop task only.
  const char* currentActivityName() const;
  // What keeps the device from being idle, or nullptr when nothing does: "transition" (an
  // activity change is queued), "input" (a press or gesture not yet handled), "render" (a frame
  // queued, drawing or still refreshing, or Activity::hasPendingScreenWork()), "background"
  // (Activity::hasPendingBackgroundWork()). `includeBackground` false asks only whether the screen
  // has settled. Loop task only.
  const char* busyReason(bool includeBackground, bool withPictures = true);
#if SERIAL_TEST_API
  // For the serial CMD:PAGE: Activity::sendPageOnScreen() of the activity on top. Loop task, under
  // RenderLock(ExclusiveActivityAccess).
  const char* sendPageOnScreen();
#endif

  // True when a reader-scoped `action` configured on `button` goes to the activity on top instead
  // of falling through as the raw press: always for the reader itself, and for another screen only
  // when it opts in (Activity::takesButtonAction()).
  bool currentKeepsConfirmGestures() const;
  bool currentTakesButtonAction(CrossPointSettings::BUTTON_ACTION action, MappedInputManager::Button button) const;

  // Dispatch a globally-configured button action to the current activity.
  // Reader-specific actions (page navigation, TOC, bookmarks, footnotes) are forwarded
  // to the reader on top, and to another screen only for what it opted into through
  // currentTakesButtonAction(); others are no-ops in other contexts.
  void dispatchButtonAction(CrossPointSettings::BUTTON_ACTION action, uint8_t pagesTurnedAhead);
#if CP_TOUCH_UI
  // The same, for a gesture bound to a point of the page, with that point (Activity::onButtonActionAt()).
  void dispatchButtonActionAt(CrossPointSettings::BUTTON_ACTION action, int x, int y);
#endif

  // Offer a manual force refresh to the activity on top. False when it leaves the refresh to the
  // caller -- see Activity::handleForcedRefresh().
  bool handleForcedRefresh(HalDisplay::RefreshMode mode);

#if CP_TOUCH_UI
  // Pull the reading-light submenu down from the top edge, from whatever screen is up.
  // Global rather than reader-only on purpose: reaching the light from the home screen in
  // the dark is most of what a quick route to it is for, and taps/long taps are reader-only
  // so a swipe is the only gesture that can serve both. Also serves requestLightPanel().
  void dispatchLightPanelGesture();
  // Open the light drawer as the swipe does, for a key or gesture bound to it (BTN_LIGHT_PANEL). main.cpp runs actions
  // before this tick's activity loop, so this only asks: dispatchLightPanelGesture() opens it after that loop, where
  // nothing the activity draws can land in the frame it prepares for the drawer.
  void requestLightPanel() { lightPanelRequested = true; }
  // The global action (Sleep, Toggle Touch Lock) the light drawer closed for since the last call, else BTN_DEFAULT.
  // main.cpp runs it as it does a key's, after the screen below the drawer has been drawn again.
  CrossPointSettings::BUTTON_ACTION takeDrawerAction() {
    return std::exchange(drawerAction, CrossPointSettings::BTN_DEFAULT);
  }
  // Turn a tap on the on-screen button-hint strip into the button press it depicts, so the
  // four labels at the bottom work as touch targets on every screen that draws them. Runs
  // after the current activity's loop() so screens that handle touch themselves win; see
  // the definition for why that ordering matters.
  void dispatchListTap();
  // A vertical swipe over a painted list pages it, by injecting the list page button. See the
  // definition for why this is a synthesis rather than a per-screen handler.
  void dispatchListSwipe();
  void dispatchHintStripTap();
  // An inward swipe from the left edge is Back, outside the reader, on a screen that allows it
  // (Activity::backsOutOnEdgeSwipe).
  void dispatchEdgeSwipeBack();
#endif  // CP_TOUCH_UI

  // Paints the "working on it" banner before a queued transition runs, or before slow work a screen does in place:
  // the Library reading a large folder on a tab switch. On the loop task, with or without the render lock held.
  // See the .cpp.
  void showBusyIndicator();

  // If immediate is true, the update will be triggered immediately.
  // Otherwise, it will be deferred until the end of the current loop iteration.
  void requestUpdate(bool immediate = false);

  // Trigger a render and block until it completes.
  // Must NOT be called from the render task or while holding a RenderLock.
  void requestUpdateAndWait();

  // True when a further render has already been requested while the current one is still
  // running — the frame being rendered is superseded before it is even on screen. Intended
  // to be called FROM the render task, as late as possible, so a long but purely cosmetic
  // tail of a render (the reader's anti-aliasing touch-up) can be dropped for a page that
  // is about to be replaced. Never skip anything the next frame depends on: the answer is
  // advisory and can flip to true a moment after it is read.
  bool isUpdateSuperseded() const;
};

extern ActivityManager activityManager;  // singleton, to be defined in main.cpp
