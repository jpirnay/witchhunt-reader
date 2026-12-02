# Refresh policy PR 2: one weighted debt, paid at checkpoints, on every board (implementation plan)

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Every board cleans its menus by one rule. Each FAST adds the pixels it moved off black, in pages, to one
debt, and Refresh Frequency is the budget. An owed clean is paid at the next activity change (except an overlay
opening) or tab change. It is never paid mid-list and never dropped.

**Architecture:**
- A pure header, `lib/GfxRenderer/RefreshPolicy.h`, holds:
  - the weighing: `countLeavingBlack`, `pagesFromCount`;
  - the state machine: `RefreshDebt`, with the debt, the budget, the pending checkpoint and the decision.
- `GfxRenderer` owns one `RefreshDebt` and consults it in each B/W ship call. It replaces `fastRefreshesSinceFull_`,
  `noteRefresh`, `ghostClearingHalfWorthwhile` and `GHOST_CLEARING_FAST_BUDGET`.
- `ActivityManager` marks checkpoints and feeds the budget, and so does `TabbedUiListActivity::enterTab`.
- Popups and the busy indicator ship under a hold, so they never pay.
- The SDK gains `displayedFrame()` so Dark Mode frames can be weighed.

**Tech stack:** C++20 firmware, the FreeInk SDK submodule (`jpirnay/freeink-sdk`, branch `witchhunt`), GoogleTest.

**Spec:** `docs/superpowers/specs/2026-12-02-refresh-policy-design.md`, sections 6.1-6.3, 7 and 8 (PR 2).

**Branch:** `feat/refresh-debt` from `origin/master` after PR 1 merges, in a new worktree. Not stacked on PR 1.

## Global Constraints

- Integer maths only. Add `lib/GfxRenderer/RefreshPolicy.h` to `FLOAT_FREE` in `scripts/check_no_float.py`.
- No board-name check and no board `#ifdef` in policy code.
- `refreshFrequencyPages` keeps its key, its range 0-60 and its meaning (pages, 0 = never).
  `SETTINGS.getRefreshFrequency()`, with Dark Mode halving, is the budget.
- No new heap buffer. Weighing reads the two framebuffers that exist.
- A frame that cannot be weighed counts one page (user decision 5).
- Reader frames count one page each and are not weighed (spec 6.1). The reader's own cadence
  (`pagesUntilFullRefresh`) stays until PR 3.
- Opening an overlay is not a checkpoint; closing it is (user decision 6). The overlay marker is a plain `bool` field
  on `Activity`, not a virtual.
- The SDK commit lands on a `jpirnay/freeink-sdk` branch off `witchhunt` and is pinned. It must be on `witchhunt`
  before this PR merges (`scripts/check_sdk_pin.sh`).
- Must not break: spec section 7, every bullet.

## Review Focus

1. **A popup or the busy indicator on the first frame after an activity change.** It must not use up the checkpoint;
   the screen's own first frame pays.
   - Test `HeldFrameNeitherPaysNorClearsCheckpoint` in Task 2.
   - Device: Settings entry with a "Loading" popup, Task 8.
2. **The first frame after an activity change ships from `onEnter()` on the loop task,** before any render pass. The
   checkpoint is marked in `noteActivityChanged()`, on the loop task before `onEnter()`. Test
   `CheckpointSurvivesUntilAFrameShips`.
3. **The wake page.** The wake ships a HALF, then the reader's first frame is a checkpoint at one page. It must stay
   FAST for any budget of 2 or more. Test `WakePageGetsNoSecondClean`.
4. **Refresh Frequency 0.** No hygiene clean anywhere, menus included. Correctness HALFs (book open, reader exit,
   inversion) are unaffected. Test `ZeroBudgetNeverPays`.
5. **An explicit FAST override at a checkpoint** (`QuickOverridesActivity` arms one). It ships FAST, and the
   checkpoint stays pending for the next unheld frame. Test `ExplicitFastOverrideKeepsCheckpoint`.

---

### Task 1: The SDK's displayed frame

**Files (in `freeink-sdk/`, branch `feat/displayed-frame` off `origin/witchhunt`):**
- Modify: `libs/display/FreeInkDisplay/include/FreeInkDisplay.h` (beside `secondaryHoldsFrameOnScreen`, ~321; member
  beside `_activeMatchesGlass`, ~596)
- Modify: `libs/display/FreeInkDisplay/src/FreeInkDisplay.cpp`: every site that assigns `_activeMatchesGlass`
  (~272, 415, 434, 440, 473, 498, 523, 544, 558, 572 at `2dcb3f957`).

**Interfaces:**
- Produces: `const uint8_t* FreeInkDisplay::displayedFrame() const`. It returns `frameBufferActive` while that buffer
  holds the frame the panel shows, as the host drew it (before inversion), and `nullptr` otherwise. In
  `EINK_DISPLAY_SINGLE_BUFFER_MODE` it always returns `nullptr`.

- [ ] **Step 1: Add `bool _activeHoldsDisplayed = false;`** next to `_activeMatchesGlass`.
  - Where the code sets `_activeMatchesGlass = X && !_inverted`, also set `_activeHoldsDisplayed = X`.
  - Where it sets `_activeMatchesGlass = false`, also set `_activeHoldsDisplayed = false`.
  - The header comment explains the difference from `secondaryHoldsFrameOnScreen()`: the logical frame, valid while
    inverted.
- [ ] **Step 2: Implement `displayedFrame()`.** It returns `_activeHoldsDisplayed ? frameBufferActive : nullptr`.
- [ ] **Step 3: Build the main repo against it.** Run `pio run -e default` with the submodule at the new commit.
  Expected: `SUCCESS`.
- [ ] **Step 4: Commit in the submodule and push the branch.**

```bash
git -C freeink-sdk commit -am "feat(display): expose the frame on the panel as drawn, also while inverted"
git -C freeink-sdk push origin feat/displayed-frame
```

Commit the pin in the main repo: `chore(sdk): pin displayedFrame()`.

### Task 2: `RefreshPolicy.h` and its host tests

**Files:**
- Create: `lib/GfxRenderer/RefreshPolicy.h`
- Test: `test/refresh_policy/RefreshPolicyTest.cpp`, `test/refresh_policy/CMakeLists.txt` (pattern of
  `test/idle_gate`, include `${REPO_ROOT}/lib/GfxRenderer`), and one line in `test/CMakeLists.txt`.
- Modify: `scripts/check_no_float.py` (`FLOAT_FREE`)

**Interfaces (all in `namespace refresh`):**
- `using Pages = uint32_t;` holds pages in 1/256ths. `inline constexpr Pages kOnePage = 256;`
- `inline constexpr uint32_t kPageFractionQ16 = 0;`. The fraction of the panel's pixels that leaves black on one text
  page turn, in 1/65536ths. **0 = not calibrated yet**: `pagesFromCount` then returns `kOnePage` for any non-zero
  count. Task 7 sets it.
- `uint32_t countLeavingBlack(const uint8_t* shown, const uint8_t* next, size_t bytes, bool inverted);`
  - Framebuffer bit 1 is white.
  - Not inverted, a pixel leaves black when `shown` has 0 and `next` has 1. Inverted, when `shown` has 1 and `next`
    has 0.
  - Count over 32-bit words with `memcpy` loads (the C3 faults on unaligned loads) and `__builtin_popcount`.
- `Pages pagesFromCount(uint32_t count, uint32_t panelPixels, uint32_t pageFractionQ16 = kPageFractionQ16);`
  - It returns `count * 65536 * kOnePage / (panelPixels * pageFractionQ16)` in 64-bit, saturating at `UINT32_MAX`.
  - A count of 0 gives 0.
- `enum class Ship : uint8_t { Fast, Clean };`
- `class RefreshDebt`:
  - `void setBudgetPages(uint8_t pages)`: 0 = never.
  - `void markCheckpoint()`: a `std::atomic<bool>`, because it is set on the loop task.
  - `bool checkpointPending() const`
  - `bool cleanOwed(Pages weight) const`: `budget > 0 && debt + weight >= budget`, saturating.
  - `bool weightMatters() const`: false while `cleanOwed(0)`, so the caller may skip weighing.
  - `Ship onFast(Pages weight, bool mayPay)`:
    - If `mayPay` and a checkpoint is pending: clear the checkpoint; return `Clean` if `cleanOwed(weight)`, else add
      the weight and return `Fast`.
    - Otherwise add the weight and return `Fast`; a pending checkpoint stays pending.
  - `void onClean()`: debt = 0, checkpoint cleared.
  - `Pages debt() const`
  - The initial debt is `UINT32_MAX`: an unknown panel at boot owes a clean, as `fastRefreshesSinceFull_ = 0xFF` did.

- [ ] **Step 1: Write the failing tests.** `RefreshPolicyTest.cpp`:

```cpp
using namespace refresh;
// 8x2 panel, 2 bytes per frame; 1 = white.
TEST(CountLeavingBlack, Normal) { uint8_t a[2]={0x00,0xFF}, b[2]={0x0F,0xFF}; EXPECT_EQ(countLeavingBlack(a,b,2,false),4u); }
TEST(CountLeavingBlack, Inverted) { uint8_t a[2]={0xFF,0x00}, b[2]={0xF0,0x00}; EXPECT_EQ(countLeavingBlack(a,b,2,true),4u); }
TEST(CountLeavingBlack, BlackArrivingIsNotCounted) { uint8_t a[2]={0xFF,0xFF}, b[2]={0x00,0x00}; EXPECT_EQ(countLeavingBlack(a,b,2,false),0u); }
TEST(CountLeavingBlack, OddLengthTail) { uint8_t a[5]={0,0,0,0,0}, b[5]={0,0,0,0,0x01}; EXPECT_EQ(countLeavingBlack(a,b,5,false),1u); }
TEST(PagesFromCount, OnePageAtTheCalibratedCount) { EXPECT_EQ(pagesFromCount(6554, 65536, 6554), kOnePage); }  // 10 %
TEST(PagesFromCount, Uncalibrated) { EXPECT_EQ(pagesFromCount(1, 65536, 0), kOnePage); EXPECT_EQ(pagesFromCount(0, 65536, 0), 0u); }
TEST(RefreshDebt, BootOwes) { RefreshDebt d; d.setBudgetPages(15); d.markCheckpoint(); EXPECT_EQ(d.onFast(0, true), Ship::Clean); }
TEST(RefreshDebt, FourteenPagesThenClean) {
  RefreshDebt d; d.setBudgetPages(15); d.onClean();
  for (int i = 0; i < 14; i++) { d.markCheckpoint(); EXPECT_EQ(d.onFast(kOnePage, true), Ship::Fast); }
  d.markCheckpoint(); EXPECT_EQ(d.onFast(kOnePage, true), Ship::Clean);
}
TEST(RefreshDebt, NeverPaysWithoutCheckpoint) {
  RefreshDebt d; d.setBudgetPages(2); d.onClean();
  for (int i = 0; i < 10; i++) EXPECT_EQ(d.onFast(kOnePage, true), Ship::Fast);
  EXPECT_TRUE(d.cleanOwed(0));
}
TEST(RefreshDebt, OwedCleanPaidAtNextCheckpoint) {
  RefreshDebt d; d.setBudgetPages(2); d.onClean(); d.onFast(3 * kOnePage, true);
  d.markCheckpoint(); EXPECT_EQ(d.onFast(0, true), Ship::Clean); EXPECT_EQ(d.debt(), 0u);
}
TEST(RefreshDebt, HeldFrameNeitherPaysNorClearsCheckpoint) {
  RefreshDebt d; d.setBudgetPages(1); d.onClean(); d.onFast(kOnePage, true); d.markCheckpoint();
  EXPECT_EQ(d.onFast(0, false), Ship::Fast); EXPECT_TRUE(d.checkpointPending());
  EXPECT_EQ(d.onFast(0, true), Ship::Clean);
}
TEST(RefreshDebt, CheckpointSurvivesUntilAFrameShips) { RefreshDebt d; d.setBudgetPages(15); d.markCheckpoint(); EXPECT_TRUE(d.checkpointPending()); }
TEST(RefreshDebt, ExplicitFastOverrideKeepsCheckpoint) {  // the renderer passes mayPay=false for an override FAST
  RefreshDebt d; d.setBudgetPages(1); d.onClean(); d.onFast(kOnePage, true); d.markCheckpoint();
  EXPECT_EQ(d.onFast(0, false), Ship::Fast); EXPECT_TRUE(d.checkpointPending());
}
TEST(RefreshDebt, ZeroBudgetNeverPays) {
  RefreshDebt d; d.setBudgetPages(0); d.onFast(100 * kOnePage, true); d.markCheckpoint();
  EXPECT_EQ(d.onFast(kOnePage, true), Ship::Fast); EXPECT_FALSE(d.cleanOwed(UINT32_MAX));
}
TEST(RefreshDebt, WakePageGetsNoSecondClean) {
  for (uint8_t budget = 2; budget <= 60; budget++) {
    RefreshDebt d; d.setBudgetPages(budget); d.onClean();  // the wake's HALF
    d.markCheckpoint(); EXPECT_EQ(d.onFast(kOnePage, true), Ship::Fast) << int(budget);  // the reader's first frame
  }
}
TEST(RefreshDebt, CleanResetsAndConsumesCheckpoint) {
  RefreshDebt d; d.setBudgetPages(15); d.markCheckpoint(); d.onClean();
  EXPECT_EQ(d.debt(), 0u); EXPECT_FALSE(d.checkpointPending());
}
TEST(RefreshDebt, SaturatesInsteadOfWrapping) {
  RefreshDebt d; d.setBudgetPages(60); d.onClean(); d.onFast(UINT32_MAX - 1, true); d.onFast(kOnePage, true);
  EXPECT_EQ(d.debt(), UINT32_MAX);
}
```

- [ ] **Step 2: Run them and see them fail.** Run `cmake --build build/test --target RefreshPolicyTest`. Expected:
  `RefreshPolicy.h` not found.
- [ ] **Step 3: Implement `lib/GfxRenderer/RefreshPolicy.h`** to the interfaces above.
  - Header-only, with `<atomic>`, `<cstdint>`, `<cstring>`.
  - The header comment cites spec 6.1-6.2 and the lab figure: FAST leaves a pixel leaving black 10-12 points short on
    the X3.
- [ ] **Step 4: Run them and see them pass.** Run `ctest --test-dir build/test -R RefreshPolicy --output-on-failure`.
  Expected: `100% tests passed`.
- [ ] **Step 5: Add the header to `FLOAT_FREE`, then commit.**

```bash
git commit -m "feat(display): add the weighted hygiene debt and its checkpoint rule"
```

### Task 3: `GfxRenderer` ships through the debt

**Files:**
- Modify: `lib/GfxRenderer/GfxRenderer.h`:
  - remove `fastRefreshesSinceFull_` and `noteRefresh` (~214-229), and `GHOST_CLEARING_FAST_BUDGET` and
    `ghostClearingHalfWorthwhile` (~490-510);
  - keep `countFastRefreshes(bool)`, which now means "frames add weight";
  - remove `ghostsUnderFastRefresh()` (~560).
- Modify: `lib/GfxRenderer/GfxRenderer.cpp`: `triggerDisplay` ~2866, `triggerDisplayAsync` ~2876, `displayBuffer`
  ~2897, `displayGrayLevelBase` ~3361, `displayGray8Canvas` ~3384, `triggerGrayscaleFrame` ~3410,
  `displayOnePassFrame` ~3418, `displayGrayscaleFrame` ~3425.
- Modify: `lib/hal/HalDisplay.h/.cpp`:
  - add `const uint8_t* displayedFrame() const` (passthrough to `einkDisplay.displayedFrame()`);
  - remove `ghostsUnderFastRefresh()` (~345, ~826) once Task 5 has removed its last caller. Do it in Task 5's commit
    if the order requires.

**Interfaces:**
- Consumes: `refresh::RefreshDebt`, `refresh::countLeavingBlack` and `refresh::pagesFromCount` (Task 2);
  `HalDisplay::displayedFrame()` (Task 1).
- Produces on `GfxRenderer` (all `const`, state `mutable`, like the counters they replace):
  - `void markRefreshCheckpoint() const`
  - `void setRefreshBudgetPages(uint8_t pages) const`
  - `void weighFrames(bool on) const`: off = each FAST counts one page.
  - `class CheckpointHold`: RAII, constructed with `const GfxRenderer&`. While any hold lives, ships pass
    `mayPay=false`.
  - `refresh::Pages refreshDebt() const`, for the serial `STATE` line and logs.

- [ ] **Step 1: Write a private `HalDisplay::RefreshMode applyHygiene(HalDisplay::RefreshMode effective, bool overridden) const`,** called by the B/W ships.
  - It runs after `consumeRefreshOverride` and after `beforePushHook_`.
  - For a FAST:
    - the weight is 0 while `!fastRefreshesCounted_`;
    - `kOnePage` while weighing is off, while `!debt.weightMatters()`, or while `display.displayedFrame()` is null;
    - otherwise `pagesFromCount(countLeavingBlack(shown, frameBuffer, getBufferSize(), display.isInverted()), getBufferSize() * 8)`.
  - Then call `debt.onFast(weight, !overridden && holds == 0)`. `Ship::Clean` returns `HALF_REFRESH`.
  - For any other mode: `debt.onClean()`.
  - Log one line, `LOG_DBG("RFSH", "w=%lu debt=%lu ck=%d -> %s", ...)`.
- [ ] **Step 2: `consumeRefreshOverride` tells whether an override was consumed.** Add a `bool* overridden = nullptr`
  out-parameter.
- [ ] **Step 3: Wire the ship calls.**
  - `displayBuffer`, `triggerDisplay`, `triggerDisplayAsync` and `displayOnePassFrame` take `applyHygiene` in place of
    `noteRefresh`.
  - The gray paths call `debt.onClean()` when their effective mode is not FAST, and nothing otherwise: a gray pass
    adds no weight and does not use up a checkpoint (spec 6.1).
- [ ] **Step 4: Build `default`.** Expected: `SUCCESS`. Compile errors in `ActivityManager`/`Settings` are expected
  until Tasks 4-5. If they block the build, do Tasks 3-5 as one commit sequence and build at the end of Task 5.
- [ ] **Step 5: Commit** `refactor(display): ship every b/w frame through the hygiene debt`.

### Task 4: Activity changes are checkpoints, overlays excepted

**Files:**
- Modify: `src/activities/Activity.h`: a protected `bool opensAsOverlay_ = false;` set by overlays in their
  constructors, and a public `bool opensAsOverlay() const`. The comment explains why it is not
  `overlaysScreenBelow()`: that one is touch-only and steers the touch gate.
- Modify, setting `opensAsOverlay_ = true` in each constructor:
  - `src/activities/util/FrontlightPanelActivity.*`
  - `src/activities/util/ConfirmationActivity.*`
  - `src/activities/reader/QuickOverridesActivity.*`
  - `src/activities/reader/DictionaryWordSelectActivity.*`
- Modify: `src/activities/ActivityManager.h/.cpp`:
  - `noteActivityChanged()`: `renderer.weighFrames(!currentActivity->isReaderActivity())`, and unless
    `currentActivity->opensAsOverlay()`, `renderer.markRefreshCheckpoint()`.
  - The render pass (~196): replace `armGhostClearingRefresh(clockOnly)` with
    `renderer.setRefreshBudgetPages(SETTINGS.getRefreshFrequency())`, and keep `countFastRefreshes(!clockOnly)`.
  - Delete `armGhostClearingRefresh`, `activityChangesRendered` (if nothing else reads it), `wakePageOnPanel` and
    `notePanelShowsWakePage`.
- Modify: `src/main.cpp` ~1931: delete the `notePanelShowsWakePage()` call and its comment.
- Modify: `src/activities/network/CrossPointWebServerActivity.cpp` ~255-257: delete the `armGhostClearingRefresh()`
  call. The activity change has marked the checkpoint. Its comment becomes: the first frame pays an owed clean like
  any screen.
- Modify: `lib/hal/HalCapabilities.h` ~236-244: delete `clearsGhostsOnEveryScreen()`.
- Modify: `src/activities/MinuteTick.h`: the comment's `armGhostClearingRefresh` reference becomes "adds no weight to
  the debt (`RefreshPolicy.h`)".

**Interfaces:**
- Consumes: Task 3's `GfxRenderer` API.
- Produces: `bool Activity::opensAsOverlay() const`.

- [ ] **Step 1: Make the changes above.** Make sure every `currentActivity` assignment site (`ActivityManager.cpp`
  ~425, ~507, ~572) reaches `noteActivityChanged()`.
- [ ] **Step 2: Check no reference is left.**

Run: `grep -rn "armGhostClearingRefresh\|clearsGhostsOnEveryScreen\|notePanelShowsWakePage\|wakePageOnPanel" src lib`
Expected: no output.
- [ ] **Step 3: Build `default`.** Expected: `SUCCESS` once Task 5 is in.
- [ ] **Step 4: Commit** `feat(activities): every activity change but an overlay's opening is a refresh checkpoint`.

### Task 5: Tab changes are checkpoints; Settings loses its gate

**Files:**
- Modify: `src/activities/TabbedUiListActivity.cpp` `enterTab` (~48-59): call `renderer.markRefreshCheckpoint();`
  after `onTabSelected(slot)`, on both the `barFocus` path and the row path.
- Modify: `src/activities/settings/SettingsActivity.cpp`:
  - delete `needsHalfRefresh` and every assignment (~47, 309, 316, 325, 335, 347, 393);
  - delete the gated block (~477-490);
  - the ship becomes `renderer.displayBuffer(HalDisplay::FAST_REFRESH);`.
- Modify: `src/activities/settings/SettingsActivity.h`: drop the member.
- Modify: `src/activities/settings/SettingsSubmenuActivity.cpp/.h` the same way (~15, 24, 37, 74, 108-121).
- Modify: `lib/GfxRenderer/GfxRenderer.h` and `lib/hal/HalDisplay.*`: delete `ghostsUnderFastRefresh()`, which has no
  caller now.

- [ ] **Step 1: Make the changes.** Run `grep -rn "needsHalfRefresh\|ghostClearingHalfWorthwhile\|ghostsUnderFastRefresh" src lib`. Expected: no output.
- [ ] **Step 2: Build `default`, `gh_release`, then the full host suite.** Expected: `SUCCESS`, `SUCCESS`,
  `100% tests passed`.
- [ ] **Step 3: Commit** `feat(settings): tab changes pay an owed clean; drop the dropped-half gate`.

### Task 6: Popups and the busy indicator never pay

**Files:**
- Modify: `src/components/themes/BaseTheme.cpp`: `shipPopup` (~1087-1094) and `fillPopupProgress` (~1171-1182) ship
  inside `GfxRenderer::CheckpointHold hold(renderer);`.
- Modify: `src/activities/ActivityManager.cpp` `showBusyIndicator`: the ship sits inside a `CheckpointHold`.

- [ ] **Step 1: Wrap the three ships.** Each hold is scoped to the ship call only.
- [ ] **Step 2: Check that no other popup ship bypasses `shipPopup`.**

Run: `grep -rn "PopupShip::Caller" src`
Expected: each caller ships its popup itself. Wrap that ship too, unless it is the screen's own frame.
- [ ] **Step 3: Build `default`.** Expected: `SUCCESS`.
- [ ] **Step 4: Commit** `fix(ui): popups and the busy indicator leave the refresh checkpoint to the screen`.

### Task 7: Calibrate one page, measure the weighing, update the docs

**Files:**
- Modify: `lib/GfxRenderer/RefreshPolicy.h` (`kPageFractionQ16`)
- Modify: `src/network/html/shared/SettingsHelp.js.inc`. The `refreshFrequencyPages` text becomes exactly: "Pages'
  worth of change between cleaning refreshes, in menus as in books; menus clean when you change screen or tab. 0 means
  never."
- Modify: `docs/secondary-buffer-management.md` (the wake paragraph that names `clearsGhostsOnEveryScreen`), and
  `docs/activity-manager.md`, which gains a section "Refresh hygiene": the debt, the checkpoints, the overlays, the
  hold.
- Modify: `lib/hal/HalCapabilities.h`, `src/activities/MinuteTick.h`: stale comments.

- [ ] **Step 1: Take screenshots.** On the X4 and on the X3, open a plain text EPUB at the default font and size.
  Take `SCREENSHOT`s of 21 consecutive pages with `tools/devctl.py`, light mode.
- [ ] **Step 2: Compute the fraction.** A scratchpad script (not committed) counts, for each consecutive pair, the
  pixels black in page n and white in page n+1, as a fraction of the panel. Take the median per board. Set
  `kPageFractionQ16 = round(mean of the two medians * 65536)`, and write the two medians and the date in its comment.
- [ ] **Step 3: Measure the weighing time on the X3.** Wrap the weighing in `applyHygiene` with a
  `LOG_DBG("RFSH", "weigh %lu us", ...)` and run the Home <-> Settings loop. If the median is above 3000 us, weigh
  every 2nd row and double the count; record the figure in the commit message. Remove the timing log afterwards.
- [ ] **Step 4: Update the help text and the docs.** Run `python3 scripts/build_html.py` through the normal build.
- [ ] **Step 5: Commit** `chore(display): calibrate one page of refresh debt; document the hygiene rule`.

### Task 8: Device runs, full suite, PR

- [ ] **Step 1: The X3,** claimed as in PR 1. Logs show `RFSH` and `X3_DRF_*`.
  - Home <-> Settings ten times: FASTs until the debt reaches 15 pages, then one `X3_DRF_half` at an entry, never
    mid-list. Photograph Home and Settings after the run.
  - Settings tab switches: the owed clean lands on a tab change.
  - Light drawer, or the Confirmation dialog on the X3, with a clean owed: FAST on open, the clean on close.
  - Dark Mode: frames are weighed (the `RFSH` weight differs from 256 on cursor moves).
  - Reader: book open, 20 pages, exit. Cadence as on master, and no second clean after a wake into the book.
- [ ] **Step 2: The X4:** the same Home <-> Settings loop. The first menu cleans appear (HALF ~1.75 s) at
  checkpoints only.
- [ ] **Step 3: The Murphy and the T5S3,** if the user makes them available (the `murphy-test-flashing` memory). A
  menu loop: no clean on every screen change any more, and cleans at checkpoints once owed.
- [ ] **Step 4: Before the PR:** the full host suite on the final tree, merge master, and run it again
  (`100% tests passed`). Build `default` and `gh_release`; CI builds the rest. Run `pio check` with cppcheck 2.20 if
  it is available.
- [ ] **Step 5: The SDK.** Ask the user before merging `feat/displayed-frame` into `witchhunt`. Re-pin to the
  `witchhunt` commit.
- [ ] **Step 6: Push `feat/refresh-debt` and open the PR.**
  - The body:
    - the rule in three lines;
    - per-board behaviour changes (X4 menus now clean at checkpoints; Murphy and T5S3 stop cleaning every screen);
    - the device results;
    - the calibration figures;
    - RAM and Flash compared with master.
  - Then run `gh pr checks`.
