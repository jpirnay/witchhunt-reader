# Activities and the ActivityManager

An activity is one screen. `ActivityManager` (`src/activities/ActivityManager.h`) owns the activity stack and the one render task, and makes sure only one activity is active at a time. This page is the reference for writing an activity: the base class, navigation, results, the task and locking model, and the pitfalls.

Related headers: `src/activities/Activity.h` (base class), `ActivityResult.h` (result types), `RenderLock.h`.

## The model

```text
┌──────────────────────────────────────────────────────────┐
│ Main Task (Arduino loop)                                 │
│                                                          │
│  activityManager.loop()                                  │
│    ├── currentActivity->loop()                           │
│    │     ├── handle input                                │
│    │     ├── update state (under RenderLock)             │
│    │     └── requestUpdate()                             │
│    ├── process pending action (Push / Pop / Replace)     │
│    └── if requestedUpdate: ──notify──► Render Task       │
│                                         (single, shared) │
│                                         10 KB stack      │
│                                         global mutex     │
│                                                          │
│  Activity Stack:                                         │
│  ┌──────────┬──────────┬──────────┐    ┌──────────┐     │
│  │ Home     │ Settings │ Wifi     │    │ Keyboard │     │
│  │ (stack)  │ (stack)  │ (stack)  │    │ (current)│     │
│  └──────────┴──────────┴──────────┘    └──────────┘     │
│   stackActivities[]                    currentActivity   │
└──────────────────────────────────────────────────────────┘
```

- There is one render task and one render mutex for the whole firmware, not one per activity.
- Navigation requests (`replaceActivity`, `pushActivity`, `popActivity`) do not act at once. They set a pending action that `ActivityManager::loop()` runs after the current `loop()` returns. An activity is never destroyed while its own code is on the stack.
- There is no `onPause` / `onResume`. A buried activity is kept alive but gets no `loop()` and no `render()`.
- Results come back through a callback passed to `startActivityForResult()`, not through a separate method.

## Writing an activity

Derive from `Activity` and pass a name, the renderer and the input manager:

```cpp
class MyActivity final : public Activity {
 public:
  MyActivity(GfxRenderer& r, MappedInputManager& m) : Activity("MyActivity", r, m) {}
  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
};
```

Do not take navigation callbacks (`goBack`, `goHome`) in the constructor. Use `finish()`, `onGoHome()` or the `activityManager` navigation functions described below.

### onEnter() and onExit()

Call the base class first in `onEnter()` and last in `onExit()`. The base versions reset the touch and hint-strip state and log.

```cpp
void MyActivity::onEnter() {
  Activity::onEnter();
  // allocate resources, load state
  requestUpdate();
}
void MyActivity::onExit() {
  // free resources
  Activity::onExit();
}
```

- `onEnter()` runs on the main task, after the manager has made the activity current. Request the first render here.
- `onExit()` runs just before the activity is deleted. Free what you allocated. Keep it short and do not block.
- Neither function creates or destroys a render task. The manager creates it once in `ActivityManager::begin()`.

### loop()

`loop()` runs on the main task every iteration while the activity is current. Read input, change state, call `requestUpdate()`. Any state that `render()` also reads must be changed under a `RenderLock` (see below). Do not draw from `loop()`.

### render()

`render(RenderLock&&)` runs on the render task with the render mutex held. It must:

- only read state; never navigate or `finish()` from it,
- draw through `renderer` (and `GUI`) and finish with `renderer.displayBuffer()`,
- not call `requestUpdateAndWait()` (it asserts).

Other virtual hooks (`skipLoopDelay`, `preventAutoSleep`, `keepAwake`, `usesWifi`, `redrawVisibleFrame`, `handleForcedRefresh`, `selectListRow`, `pageList` and so on) are documented in `Activity.h`. Override only what the screen needs.

## Navigation

### Push vs replace

On an ESP32-C3 heap fragmentation is a real constraint, especially when the next activity is heavy (EPUB reader, TLS sync). The choice of call decides whether the caller's memory is freed first.

| Call                                               | Current activity                | Stack            | When to use                                                 |
|----------------------------------------------------|---------------------------------|------------------|-------------------------------------------------------------|
| `replaceActivity()` / `goTo*()` / `replaceWith*()` | **destroyed** (onExit + delete) | cleared          | Forward flow: the caller has no reason to stay resident     |
| `pushActivity()` / `startActivityForResult()`      | kept alive on stack             | parent preserved | Modal result flow: the caller needs to resume with a result |

Default to replace. Push only when a still-living parent must receive a result (keyboard entry, confirmation dialog, chapter picker). For one-way transitions such as opening a book, going to settings or switching tabs, replace, so the parent is freed before the next activity runs.

### Navigating

From any activity method:

```cpp
activityManager.goToSettings();
activityManager.goToReader(path);
activityManager.replaceActivity(std::make_unique<MyActivity>(renderer, mappedInput));
```

`replaceActivity()` destroys the current activity and clears the stack. The `goTo*()` helpers are thin wrappers around it. The full list is in `ActivityManager.h`. `goHome()` is the hard reset to the home screen.

A book the user opens goes through `replaceWithReader(path, hint)` (Home, the Library, All Files, Bookmarks) or `openBook(path)` (the finished-book screen's next book, `CMD:ACT:READER`). Both arm a HALF refresh for the book's first page, because a FAST diff over the screen it was opened from leaves that screen ghosting through. Pictures are left out, since the image viewer draws its own HALF. `goToReader(path)` arms nothing. It is for the reader's own resumes: after a boot, where `main.cpp` sets the refresh, and back into the book after a KOReader sync.

### Starting a child and receiving its result

Use `startActivityForResult()` when the parent needs an answer:

```cpp
void MyActivity::launchWifi() {
  startActivityForResult(
      std::make_unique<WifiSelectionActivity>(renderer, mappedInput),
      [this](const ActivityResult& result) {
        if (result.isCancelled) return;
        const auto& wifi = std::get<WifiResult>(result.data);
        onWifiDone(wifi.connected);
      });
}
```

The child reports back with `setResult()` and `finish()`:

```cpp
setResult(WifiResult{.connected = true, .ssid = ssid});
finish();

// to cancel:
ActivityResult res;
res.isCancelled = true;
setResult(std::move(res));
finish();
```

- `startActivityForResult()` moves the parent onto the stack and makes the child current.
- `finish()` queues a pop. Once `currentActivity->loop()` returns, in the same `ActivityManager::loop()` iteration, the manager deletes the child, makes the parent current again, calls the parent's result handler with the child's result, and requests a re-render of the parent (unless the handler queued another transition).
- Result types are the structs in `ActivityResult.h`, held in the `ResultVariant`. A new result type goes into that variant. A child that calls `finish()` without `setResult()` delivers an empty result (`std::monostate`) with `isCancelled` false, so check the variant before `std::get`.
- The handler is moved out before it runs, so it may start another child with `startActivityForResult()`.
- Capturing `this` in the handler is safe: the parent stays alive on the stack while the child runs.

### When the heap has no room for the screen

Open a screen with a plain `std::make_unique<MyActivity>(...)` and hand the result on, without a check. `Activity` takes its memory from `ScreenMemory` (`src/activities/ScreenMemory.h`). When there is no block large enough, that logs the size, shows "Not enough memory" until a press, and gives an empty pointer where any other class would restart the device. Then:

- `startActivityForResult()` treats it as a screen that was left at once: the handler gets a result with `isCancelled` true and no data. So a handler that reads its result although the screen was cancelled (a menu that applies its rows on Back) has to ask for the variant first (`std::get_if`).
- `replaceActivity()` returns false and the current screen stays. A screen that shows nothing of its own and was only on the way to the new one, as `ReaderActivity` is, asks and leaves. With no screen at all (the first after a start) the device restarts.

Three kinds of code still ask for themselves, and make the screen with `makeUniqueNoThrow` (`lib/Memory/Memory.h`), which says that it may be empty: code that calls the new screen before it opens it, code that changes something for it (a `ReturnHint`, a refresh mode, a saved session), and code for which a cancelled screen is an answer it stores (`PackOffer::ask()`).

A screen whose `onEnter()` takes more than a little from the heap (rows, labels) overrides `heapToEnter()` and returns how much, in all and in its largest block. `pushActivity()` and `replaceActivity()` ask `ScreenMemory::hasRoomFor()` with it, keep some room to draw on top, and drop a screen the heap cannot open: from there on it is an empty pointer, as above. The heap is asked while the screen before is still there, so the answer is on the safe side. `SettingsActivity` and `SettingsSubmenuActivity` do this. So take such memory in `onEnter()`, not in the constructor, which has run by then: what a constructor allocates is not covered, nor is what a screen allocates later. Both follow the rules of `docs/memory-allocation-strategy.md`.

Better than a check is not to need the memory: Settings holds the rows of the tab in view, not of all four, and the option picker (`EnumSelectionActivity`) makes a label when it lays its row out.

### Leaving a flow: finish(), onGoHome(), goHome()

- `finish()`: with a non-empty stack, pops back to the parent. With an empty stack (the activity was launched by a replace), it falls through to `returnFromChild()`.
- `onGoHome()`: "up and out". It calls `returnFromChild()`, so a long press of Back in a reader returns to the view that opened the book, not always Home.
- `activityManager.goHome()`: hard reset to Home. Clears the return hint.

### The ReturnHint pattern

Replace destroys the parent, but Back should still return to where the user came from. `ActivityManager` keeps one `ReturnHint` for that:

```cpp
enum class ReturnTo : uint8_t { Home, Library, AllFiles, GlobalBookmarks };

struct ReturnHint {
  ReturnTo target = ReturnTo::Home;
  std::string path;              // FileBrowser directory to restore
  std::string selectName;        // item to re-focus (file name, book title)
  int selectIndex = -1;          // e.g. the Home carousel's index
  std::string selectionContext;  // optional activity-specific restore key
  int selectBookmarkIndex = -1;  // optional bookmark index for GlobalBookmarks
};
```

A parent records a hint before a forward flow. When the launched activity, or anything it chains to, exits with an empty stack, `returnFromChild()` consumes the hint and routes to the right parent, restoring its selection. With no hint it calls `goHome()`.

`ReturnTo::Library` routes through `goToLibrary()`: `selectIndex` carries the Library tab, `path` the Books tab's folder, and `selectionContext` the hash of the author open on the Authors tab, if any. `ReturnTo::AllFiles` reopens the file browser in its All Files mode.

There are two ways to set a hint.

1. The dedicated wrappers `replaceWithReader(path, hint)` and `replaceWithFileBrowser(path, hint, focusName)`, which record the hint and replace in one call:

   ```cpp
   // HomeActivity, opening a recent book
   ReturnHint hint;
   hint.target     = ReturnTo::Home;
   hint.selectName = path;   // book to re-focus in the recents strip
   activityManager.replaceWithReader(path, std::move(hint));
   ```

   `FileBrowserActivity` builds its hint in `returnHint()`, so closing a book comes back to the Library tab, folder or author, and row it was opened from.

2. `setReturnHint()` followed by any plain `goTo*()`:

   ```cpp
   // HomeActivity, opening Settings
   ReturnHint hint;
   hint.target      = ReturnTo::Home;
   hint.selectIndex = selectorIndex;   // restore focus on the same menu entry
   activityManager.setReturnHint(std::move(hint));
   activityManager.goToSettings();     // parent destroyed; hint survives
   ```

Plain `goTo*()` helpers leave the hint alone, so it survives chains such as Home, Reader, KOReaderSync, Reader, back to Home. These clear or overwrite it: `goHome()`, the `replaceWith*()` helpers (they set their own), `goToGlobalBookmarks(hint)` (it takes its own), and `returnFromChild()` (it consumes it). `clearReturnHint()` drops it explicitly.

## Task model

The firmware runs on two kinds of chip. The Xteink X3 and X4 use an ESP32-C3, a single-core RISC-V part. The X4 Pro and the LilyGo T5 S3 use a dual-core ESP32-S3. `ActivityManager::begin()` creates the render task with `xTaskCreatePinnedToCore()`, priority 1, 10 KB stack, on CPU 1 when the part has two cores and on CPU 0 otherwise. On the S3 the pin keeps multi-second page builds and cover decodes off CPU 0, where the system and Wi-Fi tasks and the idle-task watchdog live. The render stack is 10 KB because the render task runs the deepest call chains (page build, CSS resolve, image decode) and its stack abuts the heap top, so an overflow shows up as heap corruption elsewhere.

```text
┌──────────────────────┐     ┌──────────────────────────┐
│ Main Task            │     │ Render Task              │
│ (Arduino loop)       │     │ (ActivityManager-owned)  │
│ Priority: 1          │     │ Priority: 1              │
│                      │     │                          │
│ Runs:                │     │ Runs:                    │
│ - gpio.update()      │     │ - ulTaskNotifyTake()     │
│ - activity->loop()   │     │   (blocks until notified)│
│ - pending actions    │     │ - RenderLock (mutex)     │
│ - sleep/power mgmt   │     │ - activity->render()     │
│ - requestUpdate →────┼─────┼─► xTaskNotify()          │
│   (end of loop)      │     │                          │
└──────────────────────┘     └──────────────────────────┘
```

On every board the two tasks take turns on one core (the S3's loop task runs on core 1 as well, `CONFIG_ARDUINO_RUNNING_CORE`), at the same priority: the other one runs wherever one waits, and at the end of a time slice of 1 ms. The main task runs `loop()` and, at the end of the iteration, notifies the render task if an update was requested. The render task wakes, takes the mutex, calls `render()`, releases the mutex and blocks again.

Do not call `xTaskCreate` inside an activity. If a screen seems to need a background task, propose a lifecycle-aware worker abstraction first.

## The render mutex and RenderLock

One FreeRTOS mutex (`renderingMutex`, private to `ActivityManager`) protects state shared between `loop()` and `render()`. They run on different tasks, so anything `render()` reads and `loop()` writes must be guarded. `RenderLock` (`RenderLock.h`) is the RAII wrapper:

```cpp
class RenderLock {
 public:
  enum class Mode { Blocking, Try };
  explicit RenderLock(Mode mode = Mode::Blocking);  // acquire the global mutex
  explicit RenderLock(Activity&);                   // same; parameter unused
  explicit RenderLock(ExclusiveActivityAccess);     // mutex AND no render pass in flight
  ~RenderLock();                                    // releases if still held
  bool ownsLock() const;                            // false after a failed Try
  void unlock();                                    // early release
  static bool peek();
};
```

Activities use the plain constructor. `ExclusiveActivityAccess` is for the manager's own transitions: the render task drops the mutex mid-pass and keeps using the activity, so code that destroys the current activity must wait for the pass to end, not just for the mutex.

`Mode::Try` takes the mutex only if it is free at that instant and never waits. Check `ownsLock()` before touching guarded state. It is for loop-task code that reads render-owned state but would rather skip a tick than stall input behind a render pass, such as the reader's `skipLoopDelay()`, `preventAutoSleep()` and `shouldSkipPeriodicUpdate()` hooks. It answers "is the mutex free", not "is a pass in flight": a Try can succeed while the render task has dropped the mutex mid-pass.

```cpp
// In loop(): guard state that render() reads
void MyActivity::loop() {
  if (somethingChanged) {
    RenderLock lock;
    state = newState;        // render() cannot run while the lock is held
  }
  requestUpdate();           // after the lock is released
}

// In render(): the lock is passed in and held for the whole call
void MyActivity::render(RenderLock&&) {
  renderer.clearScreen();
  renderer.drawText(/* ... */);
  renderer.displayBuffer();
}
```

Keep critical sections short. Acquire, change state, release, then do blocking work:

```cpp
// WRONG: render is blocked for the whole network call
RenderLock lock;
state = LOADING;
auto result = http.get(url);
state = DONE;

// CORRECT
{ RenderLock lock; state = LOADING; }
requestUpdate(true);          // show "Loading..." before we block
auto result = http.get(url);  // lock not held
{ RenderLock lock; state = DONE; }
requestUpdate();
```

## requestUpdate() and requestUpdateAndWait()

```text
requestUpdate()                 requestUpdate(true)           requestUpdateAndWait()
───────────────                 ───────────────────           ──────────────────────
Sets a flag. Render starts      Notifies the render task      Notifies the render task and
after loop() returns and        at once. Does not wait for    blocks the caller until the
the manager sees the flag.      the render to finish.         render is done.
```

- Default `requestUpdate()` is deferred and batched. Several state changes in one `loop()` give one render. Use it almost always.
- `requestUpdate(true)` only when the render must start before the current function returns, for example before a blocking network call.
- `requestUpdateAndWait()` when the screen must show the new state before you go on (for example "Checking for update..." before an API call). Use sparingly.

`requestUpdateAndWait()` asserts that the caller is not the render task, does not hold a `RenderLock`, and that no other task is already waiting (only one waiter is supported). Holding the lock while waiting would deadlock: the render task needs the mutex to run `render()`, and the caller holds it while waiting for `render()` to finish.

An activity can call `isUpdateSuperseded()` from `render()` to learn that another render is already queued, and skip a purely cosmetic tail of the current one. The answer is advisory.

## Refresh hygiene

A FAST refresh leaves residue where a pixel goes from black to white, and the residue builds up. One rule decides, on
every board, when the panel gets a cleaning refresh (`lib/GfxRenderer/RefreshPolicy.h`).

- **The debt.** Each FAST adds the pixels it moved off black, counted in pages, to one debt held by `GfxRenderer`. One
  page is the change of a page turn in a plain text book (`kPageFractionQ16`). The user's Refresh Frequency is the
  budget: the render pass sets it (`setRefreshBudgetPages()`), Dark Mode halves it, and 0 turns hygiene cleans off.
  Any clean pays the debt off: a HALF, a FULL, the X3's full sync.
- **What a frame weighs.**
  - What it moves off black against the frame on the glass (`HalDisplay::displayedFrame()`), in either polarity.
  - One page, without that frame in host memory: while the secondary buffer is lent or released, Home's carousel
    cache, the reader's one-pass mask.
  - One page for a reader's page (`weighFrames(false)`): its mode is chosen before it is drawn. A reader's page never
    pays an owed clean: it uses a pending checkpoint up, and the reader's own cadence (`pagesUntilFullRefresh`) cleans
    it, as before. A clean the debt chose behind the reader would be followed by the cadence's a page later, and a page
    planned as one-pass text would lose its anti-aliasing. One reader resolver (planned) will decide from the debt.
  - Nothing for a frame that draws only the minute tick (`countFastRefreshes(false)`), and nothing for a gray pass.
- **Checkpoints.** An owed clean is paid, as a HALF, by the first frame that may pay after a checkpoint:
  - an activity change (`noteActivityChanged()`), except an overlay opening. An overlay sets `opensAsOverlay_` in its
    constructor: the light drawer, confirmations, Quick Overrides, the dictionary's word select. Closing one returns to
    the screen below, which is an activity change and pays;
  - a tab change (`TabbedUiListActivity::enterTab()`);

  File Transfer's screen stays up for the whole session with nothing to clean it later, so it is always a HALF
  (`CrossPointWebServerActivity::showServerScreenAndReleaseBuffers()`), whatever the debt.

  A clean is never paid in the middle of a list, and never dropped: it waits for the next checkpoint.
- **Pictures leaving the glass.** A FAST leaves a picture's residue visible after one refresh, far below any budget (X3,
  2026-12-05: Home's cover showed on Settings with the debt at 10.6 of 20 pages; a HALF at that change left nothing).
  So a checkpoint frame is also a HALF when a picture on the glass is not drawn over again: Home to Settings, Home to
  Book Info. Home drawing its covers again (an overlay closing, a return from the cache) does not pay, and nothing
  pays in the middle of a list, so a carousel or a grid of covers keeps moving with FAST.
  - `GfxRenderer` keeps two boxes in panel pixels (`refresh::PictureTrail`): the pictures in the frame being drawn
    and those on the glass since the last clean. `drawBitmap()` and `drawBitmap1Bit()` record their own;
    `clearScreen()` starts a new frame; a screen that pastes covers back from a cache records the region with
    `notePicture()` (Home's cover buffer, the carousel's frame cache).
  - It follows the "Refresh after image pages" setting (`setCleanAfterPictures()`, set by the render pass), which is
    off by default where a HALF flashes black (the Picco), and it does not depend on Refresh Frequency.
- **A panel at rest (X3).** After heavy use a full sync lasts only if the panel has rested before it (#1180). So after
  30 refreshes with no 15-minute rest between them, and then 15 minutes without one, `refreshRestedPanel()` (`main.cpp`)
  shows the screen on top again with one full sync (`src/PanelRest.h`). The minute tick counts neither as use nor
  against the rest. Only where `HalCapabilities::panelNeedsHalfRefreshSettle()` holds, and only with Thorough full
  refresh on. Design: `docs/superpowers/specs/2026-12-26-x3-rest-refresh-design.md`.
- **Frames that may not pay.** Popups and the busy indicator ship under a `GfxRenderer::CheckpointHold`, and a mode
  armed with `setNextDisplayRefreshMode()` ships as asked. Neither uses up a pending checkpoint, so the screen's own
  first frame pays.
- **Correctness is not hygiene.** A book open, a reader exit, an inversion, a stale baseline: these arm a HALF with
  `setNextDisplayRefreshMode()`, and it always runs.

A screen ships its frames with `displayBuffer(FAST_REFRESH)` and leaves cleaning to the rule. Ask for a HALF yourself
only for correctness. Development builds log each decision: `RFSH w=<weight> debt=<debt> ck=<checkpoint>
kind=<frame> pic=<picture leaving> -> HALF|FAST`, weights and debt in 1/256 pages, the frame kind as
`refresh::FastFrame` numbers it (0 held, 1 a reader's page, 2 a screen).

## Lifecycle

Replace:

```text
activityManager.replaceActivity(make_unique<MyActivity>(...))  // inside currentActivity->loop()
  → pendingAction = Replace, pendingActivity = MyActivity
  (after currentActivity->loop() returns, same ActivityManager::loop() iteration)
  ├── showBusyIndicator()            // unless suppressesBusyIndicator()
  └── while (pendingAction != PendingAction::None)
        ├── RenderLock (exclusive)
        ├── oldActivity->onExit(); delete oldActivity; clear stack
        ├── currentActivity = MyActivity
        ├── unlock
        ├── MyActivity->onEnter()    // any action queued here runs in this same while loop
        └── arm input drain
```

Push and pop:

```text
Parent: startActivityForResult(make_unique<Child>(...), handler)  // inside Parent->loop()
  → handler stored on parent, pendingAction = Push
  (after Parent->loop() returns, same ActivityManager::loop() iteration)
  ├── parent moved to stackActivities
  ├── currentActivity = Child
  ├── Child->onEnter()               // any action queued here runs in this same while loop
  └── arm input drain

        ... child runs ...

Child: setResult(MyResult{...}); finish();  // inside Child->loop()
  → pendingAction = Pop
  (after Child->loop() returns, same ActivityManager::loop() iteration)
  ├── take child->result
  ├── Child->onExit(); delete Child
  ├── currentActivity = parent (popped from stack)
  ├── parent's handler(result)       // any action queued here runs in this same while loop
  ├── arm input drain
  └── requestUpdate()                // automatic re-render if no further action was queued
```

`currentActivity->loop()` is never called a second time before a queued transition destroys or buries the activity, and chained actions queued inside `onEnter()` or a result handler execute immediately in the same `while (pendingAction != PendingAction::None)` loop.

Every transition also arms an input drain: button events are discarded until all buttons are released, so the press that left one screen cannot act on the next. Queued transitions also paint a busy indicator first, unless the activity returns true from `suppressesBusyIndicator()`. A screen that does slow work in place, with nothing new on screen until it ends, calls `activityManager.showBusyIndicator()` itself, with or without the render lock held: the Library does when a tab switch or a folder it opens has to build the folder's index (`FileBrowserModel::setSlowLoadNotice`).

## Common pitfalls

**Continuing after `finish()`.** `finish()` only queues a pop; the manager destroys the activity immediately after `currentActivity->loop()` returns, in the same `ActivityManager::loop()` iteration (without calling `loop()` again). Touching members later in the same function is safe, but do not rely on the activity surviving past the return from `loop()`.

**Shared state without `RenderLock`.** If `render()` reads a value and `loop()` writes it, the write needs a `RenderLock`. Otherwise `render()` can see a half-written string or struct.

**Background tasks that outlive the activity.** The manager does not track tasks. A task created in `onEnter()` must be deleted in `onExit()` before the activity is destroyed. Better, do not create one.

**Pushing for forward navigation.** A pushed parent stays resident. For a heavy child (EPUB reader, TLS sync) on a fragmented heap, that can decide between a clean launch and OOM. Push only to receive a result. For "back to where I came from", record a `ReturnHint` and replace.

**Stale `ReturnHint`.** A hint lives until `returnFromChild()` or `goHome()` clears it or a `replaceWith*()` overwrites it. If a flow aborts down an unusual path (error screen, boot transition), the next unrelated `finish()` could consume it. Set the hint immediately before the transition, and call `activityManager.clearReturnHint()` if you abort without launching the target.

**Holding `RenderLock` across blocking calls.** See the example in the render mutex section.

**Drawing over the panel from outside a screen's render.** The light drawer, the busy indicator, a toggle notice, a screenshot and the radio's lend each need the frame on the panel in the write buffer first. They call `activityManager.ensureWriteBufferShowsPanel(what)` under the render lock: the current screen's `redrawVisibleFrame()` first, then `renderer.restoreDisplayedFrame()`, the display's copy where it knows which frame is on the panel. It returns false when neither could (the secondary lent or released, or back from a lend nobody vouched for, until the next full push): the write buffer is left as it is, and the caller draws over it knowing that, or not at all (the busy indicator skips). The reader's `redrawVisibleFrame()` takes the display's copy where it can and gives up a pre-rendered next page that the copy overwrote; where the display does not know the frame it draws its page again only if a pre-render was staged. Popups drawn from a screen's own code take only the display's copy (`BaseTheme::overlayOnDisplayedFrame`): the screen's redraw must not run in the middle of a change it is making. A toggle notice has a third way while a chapter build has the secondary: a screen that answers `canDrawMessage()` draws it into a frame of its own (`drawMessageInNextFrame()`; the reader, over the page the build drew). It comes off again with a frame of the screen's: `owePanelFrame()` is for a screen whose passes draw only what is new, as the reader's do during a build.

**Restoring the frame again on a path that already prepared it.** `dispatchLightPanelGesture()` runs the routine, and in the reader that may have drawn the page again over a pre-render. Any later code in the same `loop()` tick that copies the display's frame again can undo it and composite the drawer onto the wrong page. A step added between the gesture dispatchers and the pending-action loop must not copy unconditionally. `ActivityManager::framebufferPreparedThisTick` records that the frame is already prepared.
