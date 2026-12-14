# Refresh policy: one rule for every board (design, 2026-12-02)

Status: draft for approval. A builder check has been run, and its open points are settled below: user decisions
5-6, and the items marked *my call*. Evidence: `C:/tmp/x3-waveform-review/REPORT.md` (waveforms, DTM1, YACP) and
`C:/tmp/x3-waveform-review/REFRESH-POLICY.md` (the refresh map, the screen x board matrix, the inconsistencies). Both
read master `8e1f091eb`. Master is now `869685c37`, which adds `notePanelShowsWakePage()` (#995, see "Wake").

## 1. Why

The X3 shows dark traces after FAST refreshes. They are clearly visible on Settings, and on Home after another
activity. User photos 2026-12-01 were taken at room temperature.

The cause, established by reading and on the device (X3, master CI build, 2026-12-01):

- **Every FAST leaves residue on the X3.** The waveform bytes have not changed since community-sdk. The gray lab
  measured that a pixel leaving black reaches about 86 against 94-98 for white held, 10-12 points short
  (`tools/camera-lab/README.md`, "The Xteink X3"). Driving it longer gains 1.5 points, and a second drive about 2.
- **X3 menus are almost never cleaned:**
  - Home never asks for a clean.
  - Settings asks, but `ghostClearingHalfWorthwhile()` drops the request below 4 FASTs (`37d44fe94`).
  - When Settings does clean, it pays the 2.2 s full sync, because `HalDisplay::armSettleFor` turns every HALF
    through `displayBuffer`/`refreshDisplay` into one.
- **The plain `_half` (433-462 ms) clears the residue.** In an EPUB the user's "Refresh" button runs exactly that
  waveform (log: `X3_DRF_half`), and the photos show the menu residue gone.

The wider problem is that there is no single refresh policy, only about fifteen local ones:
- The same mode runs a different waveform depending on the C++ entry point.
- Three UI hygiene rules are chosen by board name: none on the X4 family, a gated Settings clean on the X3, and every
  screen plus a cadence on the Murphy and the T5S3.
- The reader has three mode resolvers.
- The override slot has no priority.

The user: *"we are already making too many distinctions for all our boards"* and *"a fast refresh will always be
destructive – we should try to intelligently deal with them"*.

## 2. Decisions made with the user

1. **One rule on every board, now.** No per-board UI hygiene policy and no frozen legacy behaviour. Boards still differ
   in what a clean costs; they do not differ in when one is owed.
2. **Refresh Frequency counts everything.** Menus, lists and the reader spend one budget, set by the existing setting.
   "Every new screen starts clean", today's Murphy and T5S3 rule, was rejected.
3. **Each FAST is weighed by what it did.** The weight is the number of pixels it moved off black, expressed in pages.
   Counting frames was rejected because it is blind to size: a cursor move would count as much as replacing a screen.
4. **The owed clean is paid at activity transitions and at tab changes in tabbed activities** (Settings, the reader
   menu). It is never paid in the middle of a list, and it is never dropped.
5. **A frame that cannot be weighed counts as one page.** The main case is Home on the X3 and X4, which keeps the
   secondary buffer as its carousel frame cache (`HomeActivity::keepRegionAsFrameCache`: about 40 ms a render
   against 360 ms). Home keeps the cache.
6. **Opening an overlay never pays.** The overlays are the light drawer, confirmations, Quick Overrides and dictionary
   word select. Closing one returns to the full screen below, which is an activity change and pays.

## 3. Goals, non-goals, anti-goals

**Goals**

- Home and Settings on the X3 stop collecting ghosts beyond the user's Refresh Frequency budget.
- A clean on the X3 costs a `_half`, not the 2.2 s full sync.
- One debt counter and one pure, host-tested policy function decide hygiene for every screen on every board, the
  reader included.
- A request means the same waveform whichever C++ entry point carries it.
- Board-name hygiene checks are gone: `clearsGhostsOnEveryScreen()`, the Settings gate, and
  `notePanelShowsWakePage()`, which the debt model makes unnecessary.

**Non-goals**

- Changing waveform bytes. Lengthening the X3's FAST black-to-white from 18 to 24 frames is a separate lab item worth
  1.5 points. Done since (jpirnay/freeink-sdk#37, 2026-12-13): 20 frames to white and no push on white that stays
  white took a list's bar trail from -3.5 to -1.0 points, at 26 ms per FAST; one-pass text's white went to 24 frames.
  The UI HALF gives the pixels that change 10 more frames (jpirnay/freeink-sdk#39): the Library's covers left on
  Home after Back went from -3 points to 0, at 128 ms per HALF.
- Per-pixel residue tracking and re-drive, the Murphy's gray-aware old plane extended to FAST residue. Dropped: it
  needs a 48 KB map the X3 cannot hold, and the lab measured it recovers about 2 points.
- Temperature compensation.
- Cleaning while the device is idle.
- The internals of gray passes, one-pass text and the gray-16 image path.
- The rule that cleans the page after pictures stays as it is (section 6.6).

**Anti-goals** (failures even if the code works)

- A clean that is owed and then dropped.
- A clean on a cursor move, a popup, the busy indicator or a minute tick.
- A new board-name check, or a `#ifdef` per board, in policy code.
- A text book whose cleaning cadence feels different from today at the same setting.
- Breaking anything in section 7.

## 4. Constraints

- **C3:** no FPU, about 380 KB of SRAM, a fragmented heap. The weight is integer arithmetic over the two framebuffers
  that already exist. No new buffer.
- **Weighing happens on the render task,** inside the `GfxRenderer` call that ships the frame, before the mode is
  decided. The render task's stack is 10 KB.
- **The weight needs the frame on the glass in host memory.** That is the case while
  `secondaryHoldsFrameOnScreen()`. The X3 can ship a FAST without it (`12c7230c`: DTM1 is the controller's own copy),
  the reader lends the secondary buffer, and C3 screens may release it.
- **The weighing time is unmeasured.** It is a pass of about 52 KB on the X3. It must be measured on the C3. If it
  costs more than a few milliseconds per frame, sample rows (every 2nd or 4th) instead.
- **Settings storage is fixed:** `refreshFrequencyPages` keeps its key, range (0-60) and meaning: pages, 0 = never.

## 5. Approaches considered

| Question | Options | Chosen |
|---|---|---|
| Which boards change | A: freeze every board but the X3 and unify the code underneath. B: one rule everywhere now | **B** (user) |
| The rule | 1: every new screen starts clean, and Refresh Frequency governs inside a screen. 2: Refresh Frequency counts everything | **2** (user). Rule 1 would cost the X4 about 1.25 s on every menu change |
| What a FAST costs | A: count frames, as the Murphy's cadence does. B: weigh by pixels moved off black | **B** (user) |
| Where the clean is paid | the next screen change or page turn | **activity transitions and tab changes in tabbed activities** (user), plus the reader's page turn |
| Make FAST itself less damaging | per-pixel re-drive; longer FAST waveforms | dropped from this work; the waveform is a separate lab item |

## 6. Design

### 6.1 The debt

- `GfxRenderer` holds one hygiene debt, an unsigned fixed-point count of pages; the builder picks the scale. It
  replaces `fastRefreshesSinceFull_`, `noteRefresh()`'s counting and `GHOST_CLEARING_FAST_BUDGET`.
- **The weight of a frame** is the number of pixels that leave black on the glass divided by `PAGE_PIXELS`.
  - A pixel leaves black when it is black in the frame on the glass and white in the frame being shipped.
  - It is computed on glass polarity: with output inverted (Dark Mode), black on the glass is the framebuffer's 1 bit.
  - `PAGE_PIXELS` is a fraction of the panel's pixel count, so one constant serves every resolution. It is calibrated
    once (section 9): the median count of pixels leaving black over 20 page turns of a plain text book, default font
    and size.
- **Which frames add their weight:** every FAST outside the reader's pages.
  - A frame drawn only for the minute tick adds 0 (`countFastRefreshes(false)`, as today).
  - A gray pass over a page adds nothing.
  - **Without the frame on the glass** (`!secondaryHoldsFrameOnScreen()`), a FAST weighs exactly one page (user
    decision 5).
    - Home on the C3 boards is the main case: it lends the secondary buffer for covers and keeps it as the carousel
      cache.
    - After any lend comes back, the SDK clears `_activeMatchesGlass`, so the first frame after a return weighs one
      page too.
- **A reader page turn weighs exactly one page,** decided before the page is drawn. *My call.*
  - The reader chooses the page's mode before it draws: the mode decides one-pass versus B/W and whether the font
    prewarm may lend the secondary buffer (`EpubReaderActivity::renderContents`).
  - The one-pass path turns the buffer holding the frame on the glass into its mask before it ships.
  - So weighing the reader would restructure three paths, and text books would keep today's cadence anyway.
  - Picture pages keep their own clean (6.6).
- **Dark Mode is weighed on the logical frame.** *My call.*
  - Today `secondaryHoldsFrameOnScreen()` is always false while the output is inverted (the SDK sets
    `_activeMatchesGlass = !_inverted` in `swapBuffers`), although the host buffer holds the logical frame.
  - The SDK gets a predicate meaning "the secondary holds the displayed frame, before inversion". The weight then
    counts on glass polarity.
  - The SDK commit lands on `witchhunt` and the pin moves in PR 2.
  - Without it, every Dark Mode FAST would weigh one page against a budget already halved.
- **Any clean resets the debt to 0:** HALF, FULL, a full sync. It resets on the mode the renderer shipped. A promotion
  inside the driver is not seen, as today.
- **Budget:** `SETTINGS.getRefreshFrequency()` pages, with Dark Mode halving as today. 0 turns hygiene cleans off
  everywhere, menus included. Today a Murphy or T5S3 cleans every screen change even at 0.

### 6.2 Checkpoints: where an owed clean is paid

A frame is a checkpoint when it is one of these:

1. **The first frame after an activity change, except opening an overlay** (user decision 6).
   - The change is the `activityChanges` / `activityChangesRendered` pair `armGhostClearingRefresh()` already reads.
   - An activity that shows itself over the screen it was opened from declares it. The overlays are the light drawer,
     confirmations, Quick Overrides, dictionary word select, and the builder's survey of similar sheets.
   - That marker must exist on every board. `Activity::overlaysScreenBelow()` is compiled out with the touch layer on
     the C3 and steers the touch gate. Use a field or a constructor flag, not a new virtual (a virtual is about 380 B
     of vtables on the C3).
   - Closing an overlay returns to the screen below, an activity change that is not an overlay opening, so it pays.
2. **The first frame after a tab change in a `TabbedUiListActivity`.** That is `enterTab()`, which serves Settings and
   the reader menu.
3. **A reader page turn.** Today's cadence point; my call, because the user named the menu cases and the reader must
   keep cleaning.

At a menu checkpoint the policy weighs the frame first, then ships a clean if `debt + weight >= budget`. At a reader
page turn the weight is one page, so the reader can decide before it draws. Otherwise it ships
FAST and adds the weight. Every other frame ships as asked and adds its weight; an owed clean waits for the next
checkpoint.

For a text book this gives today's cadence: with each page weighing about 1, a budget of 15 gives 14 FASTs and then
the clean on the 15th turn, which is `ReaderUtils::nextRefreshCycleMode` today.

Consequences, all accepted with the rule:

- **X4 family:** menus get cleans for the first time, at the occasional tab or activity change. A HALF costs about
  1.75 s against about 0.5 s for a FAST.
- **Murphy and T5S3:** they lose the clean on every screen change and their in-list cadence. Menus get faster, and
  residue builds until the next checkpoint once owed.
- **The wake:** the wake's HALF resets the debt, and the reader's first frame over the same page weighs about 0, so it
  stays FAST. `notePanelShowsWakePage()` and `wakePageOnPanel` go.
- **A dark picture page** adds a lot of weight, so the cadence clean comes sooner after it. That is the rule working,
  on every board.

### 6.3 Intents and the policy function

Callers say what they want instead of choosing a raw mode:

| Intent | Meaning | Debt | Callers today |
|---|---|---|---|
| **Update** | content changed in place (default) | adds weight | every screen's `displayBuffer(FAST)` |
| **Checkpoint** | an update at an activity, tab or page change | may pay | ActivityManager, `enterTab`, the reader resolver |
| **Clean** | hygiene now: the user's "Refresh" button, the reader's exit | resets | force refresh, `enforceExitFullRefresh` |
| **Rebase** | correctness: the panel's or the host's baseline cannot be trusted; never dropped, never demoted | resets | book open, wake, inversion, no secondary on the X4 |
| **Sync** | a picture that stays up for hours, so it gets the panel's most thorough clean | resets | sleep screens (`SleepActivity`, every HALF it ships), Screen Repair |
| **Reset** | the strongest refresh the panel has | resets | ScreenRepair, FontScalingTest |

- **`RefreshPolicy::resolve(intent, debt, weight, budget) -> {mode, newDebt}`** is a pure function in a small header
  with no HAL includes, host-tested in `test/refresh_policy/`. It holds no board knowledge.
- **The mode it returns** is FAST, CLEAN, SYNC or RESET. HalDisplay and the SDK map these to waveforms (6.4).
- **The pending-mode slot** (`setNextDisplayRefreshMode` / `consumeRefreshOverride`) becomes "the strongest pending
  intent wins", in the order Reset > Rebase > Clean > Checkpoint > Update.
  - A lower request never erases a higher one. Today `QuickOverridesActivity` arms FAST and can erase a correctness
    HALF.
  - A hold keeps a pending intent off popups, replacing the clear-and-re-arm pattern (`BookOpenRefreshHold`,
    `clearRefreshOverride`).

### 6.4 What each mode runs, per panel

One meaning per mode. The waveform is the panel's business:

- **CLEAN:** drive every pixel to its target from the frame on the glass, with the cheapest waveform that does it.
  - X3 UC8253: the plain `_half`, 433-462 ms (confirmed by the user's Refresh test, 2026-12-01).
  - SSD1677 (X4): HALF 0xD7.
  - UC8179/UC8279: GC.
  - Murphy: `def`.
  - T5S3: `epd_text`.
  - SSD2677 (Picco): `full`.
- **SYNC:** a clean that also rebuilds the controller's idea of the frame on the glass. On the X3 this is the full
  sync (`_full`, `_normal`, a settle pass, about 2.2 s). On panels with no such idea it is CLEAN.
- **RESET:** FULL as today.

**What changes on the X3:** `HalDisplay::armSettleFor` stops turning every HALF into the full sync. SYNC runs in two
cases:

- **When the Sync intent asks for it.** Sleep screens and Screen Repair keep the X3 look they have today. *My call:*
  sleep is not part of the complaint, and a sleep screen stays up for hours. PR 1 gives `HalDisplay` a way to ask for
  it; the dead `requestResync(uint8_t)` is the obvious shape.
- **Where DTM1 cannot be trusted.** The driver already forces it in these cases:
  - `begin()` or a wake with `!_redRamSynced`;
  - `setInverted`;
  - a cancelled gray pass. `3a7e90cf4`'s order, finishing a pending async refresh before
the request is armed, stays wherever a request is still armed.

`pendingX3SettlePasses` and any part of `requestResync` that the Sync request does not reuse go.

### 6.5 The reader

- One function resolves a page's mode for all three reader paths and for TXT, XTC and Markdown:
  - the fresh render (`EpubReaderActivity::renderContents`);
  - `displayBuildPage`;
  - the pre-rendered page.
- It replaces `pagesUntilFullRefresh` with the shared debt.
- Its inputs are those the three resolvers honour today: degraded secondary, the force button, the clean after a
  popup, the image-page clean, the status-bar tick and the page-turn checkpoint.
- A cadence clean is the same waveform whichever path won the pre-render race. On the X3 that is `_half`, never the
  full sync.

### 6.6 What stays a separate rule

- **The clean on the page after pictures** (`halfRefreshFlashesBlack()`, off by default on the Picco). It is a
  user-visible setting with its own reason. It becomes a Clean intent, and its board-name check becomes a driver
  trait in the last PR.
- **A picture leaving the glass (added 2026-12-05, user decision).** The debt assumes residue that builds up over pages,
  which fits text. A picture is one dark shape, and a single FAST off it leaves a copy you can see: the user's X3 showed
  Home's cover on Settings with the debt at 10.6 of 20 pages (the Home frame had weighed one page, decision 5). A
  `_half` at that change, forced with Refresh Frequency 1, left nothing. So a checkpoint frame (6.2 items 1 and 2) is
  also a clean when a picture on the glass is not drawn over again by a picture of the frame about to ship
  (`refresh::PictureTrail`, one union box in panel pixels for the frame and one for the glass since the last clean).
  It follows the page-after-pictures setting above, not Refresh Frequency. Nothing pays mid-list, so a carousel or
  a grid of covers keeps moving with FAST; Home drawing its covers again (an overlay closing) does not pay.
- **The Murphy's default Refresh Frequency of 5** (`CrossPointSettings.h`). It is a default, not a rule, and the
  Murphy is the panel that ghosts worst. My call: keep it.

## 7. What must not break (each has a recorded incident)

- The X4's FAST becomes HALF without a baseline. `setSingleBufferFastDiff` is set only after a RED seed.
- The HALF on Silent and ReaderResume boots (#158).
- A gray pass consumes the pending override.
- The busy indicator's skips (`showBusyIndicator`).
- The popup-then-page handoff on book open. A popup must not consume the book-open Rebase.
- Minute ticks and same-page redraws spend no budget (`93f422a99`).
- The moon going out with a FAST in Dark Mode.
- `3a7e90cf4`'s order wherever a settle is armed.
- Quick Resume: no second full refresh of the restored page (#995). The debt model must reproduce this; a host test
  covers it.

## 8. Order of work

Each PR ships alone, branched from `origin/master` after the previous one merges.

1. **The X3's HALF is the plain `_half`.**
   - `armSettleFor` arms only a requested SYNC, and a HALF that is the first refresh since `begin()` (builder's call:
     a non-seamless `begin()` requests the sync with no pass, which would drop the boot splash's `_normal` pass).
   - Sleep screens and Screen Repair ask for SYNC, so they look as they do today.
   - On its own it makes every Settings clean and every reader cadence about 1.5 s faster on the X3 (a
     `displayBuffer()` HALF: 2177-2198 ms before, 686-709 ms after, 2026-12-02). The force "Refresh" button outside the
     readers becomes the plain `_half` too.
2. **The policy, the debt and the menu checkpoints, on every board.** This fixes the user's complaint.
   - SDK first: the Dark Mode predicate (6.1), on `witchhunt`, then the pin bump.
   - `RefreshPolicy` with host tests.
   - Weighing in `GfxRenderer`.
   - Checkpoints at activity changes and `enterTab`, with the overlay marker.
   - Deleted: `clearsGhostsOnEveryScreen()`, the Settings and SettingsSubmenu `needsHalfRefresh` gate,
     `ghostClearingHalfWorthwhile()`, `GHOST_CLEARING_FAST_BUDGET` and `notePanelShowsWakePage()`.
   - The reader's page turns add weight, and its own cadence clean resets the debt.
   - The Refresh Frequency help text (`SettingsHelp.js.inc`) and the reference docs are updated.
   - `PAGE_PIXELS` is calibrated here (section 9).
3. **One reader resolver** (6.5).
4. **The typed override:** strongest wins, plus the hold (6.3).
5. **The X3 full-sync diet:**
   - Pages with a degraded secondary go FAST on the X3, not FULL. The X3 does not need the host frame since
     `12c7230c`.
   - Wake and sleep drop the `_normal` pass if a photo shows it changes nothing.
6. **Leftovers:**
   - The force "Refresh" button asks for Clean everywhere (since PR 1 the X3 runs the plain `_half` for it on every
     screen; the intent is still to be typed).
   - Popups stop pre-arming HALF.
   - The moon and the sleep gray base use one form.
   - `halfRefreshFlashesBlack()` becomes a driver trait.
   - `docs/design/` gets the shipped record, and this spec moves there or goes.

## 9. Verification

- **Host:**
  - table tests of `resolve()`, covering every intent, the budget edges, 0 = never, and a clean owed but not paid
    until a checkpoint;
  - weighing on synthetic frames in both polarities;
  - no frame on the glass gives one page;
  - a reader page turn adds exactly one page;
  - a minute tick adds 0;
  - opening an overlay does not pay, and closing it does;
  - the wake page gets no second clean.
- **Calibration (PR 2):** log the count of pixels leaving black for 20 turns of a plain text book on the X4 and the X3,
  default font and size. Take the median as `PAGE_PIXELS`, as a fraction of the panel. Log the weighing time on the
  C3.
- **Device, X3,** with the bank log (`X3_DRF_*`) and photos:
  - Home <-> Settings ten times;
  - Settings tab switches;
  - the reader menu's tabs;
  - 35 reader pages;
  - the same in Dark Mode;
  - a TXT first open after the Indexing popup, `3a7e90cf4`'s case, now a `_half`: photograph the result;
  - a sleep screen, still `X3_DRF_full`;
  - the light drawer opened with a clean owed: no clean, until it closes.
- **Device, X4:** the same loop, to check the cadence and see the first menu cleans.
- **Murphy and T5S3:** a menu loop, to see that the cleans move to the checkpoints.
- **Builds:** the five supported envs, plus the experimental three for the HAL PRs.

## 10. Left to the builder

- Names, the fixed-point scale of the debt, and where the intent enum lives.
- How the weighing loop counts bits on the C3 (no hardware popcount), and whether it samples rows.
- How `enterTab()` marks its next frame as a checkpoint: through `ActivityManager` or the renderer.
- How the web server activity, which paints outside `render()`, keeps getting its checkpoint (today it calls
  `armGhostClearingRefresh()` itself).
