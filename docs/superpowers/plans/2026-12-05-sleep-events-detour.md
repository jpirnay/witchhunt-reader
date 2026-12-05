# Sleep-events detour: a press wakes, failed joins back off — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** On the X3 and X4, a power press during the sleep-events boot wakes the device. A sleep join to a network that is not there gives up early, backs off to once an hour after 3 failures, and says so once.

**Architecture:** The wake gate's press classification moves into a pure stepper (`lib/hal/WakeGate.h`). The boot gate and the events boot's watch both run on it, and the stepper takes the press's origin. The events boot polls the pin in its join loop and before each plugin request. A wake there restarts with no silent target, so the boot routes like any wake. PR 2 adds a pure back-off policy (`PluginEventCore.h`) kept in NVS. Its popup goes through `ToggleNotice`.

**Tech Stack:** C++20 (no exceptions, no RTTI), Arduino-ESP32, host GoogleTest under CMake, PlatformIO.

**Spec:** `docs/superpowers/specs/2026-12-05-sleep-events-detour-design.md`

## Global Constraints

- Two PRs. PR 1 (Tasks 1–5) is a press that wakes. PR 2 (Tasks 6–10) is fail fast, back-off and the notice. PR 2 is branched from master after PR 1 merges; never stacked.
- "A stray tap waking the device" and "the gesture that started the sleep waking the device again" are failures even if everything else works (spec, Anti-goals).
- A cancelled send leaves the queue as a failed join does: no event lost.
- `WakeGate::Verdict`'s values are stored in `/.crosspoint/bootdiag.bin` (`BootDiagRing.h`, `kWakeVerdictCount = 6`). Keep NotPressed..NoSecondPress = 0..5, and append only.
- No board names in feature code. The events boot exists where `HalCapabilities::sendsSleepEventsFromCleanBoot()` holds.
- `-fno-exceptions`: function pointers, not `std::function`, for the stop checks. No floating point.
- User text goes through `tr(STR_*)`; log lines do not. New strings follow the i18n conventions (all 23 languages, upstream strings first).
- Host tests: build every target, and read "100% tests passed" (`cmake --build build/test -j 8 -- -k 0`, then `ctest --test-dir build/test --output-on-failure -j4`, from Bash).
- Firmware: build `default` and `gh_release` locally, in core dir `C:\pc3` under `C:/tmp/pio-c3.lock`. CI builds the S3 and experimental envs.
- Format new files with clang-format 21. Classes in headers need member initializers (cppcheck `noConstructor`).
- X3 device rules:
  - Write app1 only (0x650000). Check MAC 70:af:09:5f:8a:84 and decode otadata before writing.
  - Put master back in app1 afterwards.
  - Set `koSyncOnBookClose=0` during runs and restore it to 1.
  - Message every live peer before taking a device. After any TaskStop, kill leftover bash/python by PID.

## Review Focus

1. **A sleep hold kept down through the first pass's restart and released during the join, with contact bounce.**
   - Expected: no wake.
   - Tests: Task 2, `HeldAtTheStartTheHoldIsNotNew` and `ABounceRestartsTheWindow`; Task 5, X3 case 2.
2. **A press the gate refuses, then a real hold in the same join.**
   - Long-hold wake is configured, and a short tap comes first.
   - Expected: the hold wakes the device.
   - Tests: Task 2, `AReleaseAfterARefusalArmsItAgain`; Task 5, X3 case 3.
3. **Double-click wake configured, both clicks inside the join, each shorter than 100 ms.**
   - Expected: the device wakes. That is why the join loop polls every 10 ms (Task 4), not every 100 ms.
   - Tests: Task 1, `ASecondPressAfterTheDebounceIsADoubleClick`; Task 5, X3 case 4.
4. **A press held through an in-flight plugin request.**
   - Expected: the device wakes when the request returns. The unsent events stay queued and go out at the next connection.
   - Test: Task 5, X3 case 5. `drain()` has no host seam: it needs the card and the network.
5. **The X4's clock after the wake restart.**
   - The X4 has no RTC, and the wake adds one more software restart.
   - Expected: the time on Home is right.
   - Test: Task 5, X4 case.

---

## Phase 1: PR 1, a press during the events boot wakes the device

Branch `fix/sleep-events-detour` in `C:/tmp/wt-sleep-events` (the spec's commit is already on it).

### Task 1: The wake gate's classification as a pure stepper, with a press origin

**Files:**
- Create: `lib/hal/WakeGate.h`
- Create: `test/wake_gate/CMakeLists.txt`, `test/wake_gate/WakeGateTest.cpp`
- Modify:
  - `test/CMakeLists.txt` (`add_subdirectory(wake_gate)` after `press_gesture`)
  - `lib/hal/HalGPIO.h:483-530`
  - `lib/hal/HalGPIO.cpp:1121-1210`

**Interfaces:**
- Produces:

```cpp
// lib/hal/WakeGate.h: pure (no Arduino, no clock). HalGPIO::verifyPowerButtonWakeup feeds it the power pin every
// POLL_INTERVAL_MS.
class WakeGate {
 public:
  struct Gestures { bool shortAllowed = false; bool doubleClick = false; bool longHold = true; };
  enum class Verdict : uint8_t { NotPressed, ShortPress, LongHold, DoubleClick, ReleasedEarly, NoSecondPress };
  static constexpr unsigned long POLL_INTERVAL_MS = 10;
  static constexpr unsigned long BOUNCE_TOLERANCE_MS = 100;
  static constexpr unsigned long RELEASE_DEBOUNCE_MS = 30;
  static constexpr unsigned long DOUBLE_WINDOW_MS = 300;
  // The long hold is requiredMs, counted from originMs (0: the app's start), plus heldBeforeMs the press had
  // lasted by then.
  WakeGate(Gestures gestures, uint16_t requiredMs, uint16_t heldBeforeMs = 0, unsigned long originMs = 0);
  bool sample(bool pressed, unsigned long nowMs);  // true once decided; later samples change nothing
  bool decided() const;
  Verdict verdict() const;
  unsigned long decidedAtMs() const;
  unsigned long heldMs() const;  // the first press as the gate saw it, from its first sample (WakeCheck::heldMs)
};
```

- In `HalGPIO`:
  - `using WakeGestures = WakeGate::Gestures; using WakeVerdict = WakeGate::Verdict;`, so every existing `HalGPIO::Wake*` user compiles unchanged.
  - `WakeCheck verifyPowerButtonWakeup(WakeGestures gestures, uint16_t requiredDurationMs, uint16_t heldBeforeAppMs = 0, unsigned long pressSeenAtMs = 0);`

The stepper is today's loop body, moved without change:

- The first sample: released gives NotPressed; pressed with `shortAllowed` gives ShortPress; any other pressed sample also runs the loop body.
- The long-hold test becomes `now - originMs + heldBeforeMs >= requiredMs`. With origin 0 that is today's `now + heldBeforeAppMs >= requiredDurationMs`.
- `heldMs` is as today:
  - 0 for NotPressed;
  - `now - firstSample` for ShortPress and LongHold;
  - `lastSeenPressed - firstSample` for the rest.

- [ ] **Step 1: Write the failing tests** (`test/wake_gate/WakeGateTest.cpp`; the CMakeLists copies `test/light_sleep_gate/CMakeLists.txt` with `WakeGateTest`). Helper: `feed(g, pressed, from, to)` samples every 10 ms from `from` to `to`, inclusive, and returns whether any sample decided.

```cpp
using G = WakeGate::Gestures; using V = WakeGate::Verdict;
constexpr G kLongOnly{};                 // the default: long hold only
constexpr G kShort{true, false, true};
constexpr G kDouble{false, true, true};

TEST(WakeGate, ReleasedAtTheFirstSampleIsNotPressed)      // g(kLongOnly,300); sample(false,20) → true; NotPressed; decidedAtMs 20; heldMs 0
TEST(WakeGate, ShortPressAcceptsAnyPressAtOnce)           // g(kShort,300); sample(true,20) → true; ShortPress
TEST(WakeGate, LongHoldCountsFromTheAppsStart)            // g(kLongOnly,300); feed(true,20,290) → false; sample(true,300) → true; LongHold; decidedAtMs 300; heldMs 280
TEST(WakeGate, TheHoldBeforeTheAppCounts)                 // g(kLongOnly,400,1000); sample(true,20) → true; LongHold
TEST(WakeGate, ReleasedBeforeTheHoldIsRefusedAfterTheBounceTolerance)
                                                          // g(kLongOnly,300); feed(true,20,150); feed(false,160,250) → false; sample(false,260) → true; ReleasedEarly; heldMs 130
TEST(WakeGate, ABounceShorterThanTheToleranceIsTheSamePress)
                                                          // feed(true,20,100); feed(false,110,150) → false; feed(true,160,290) → false; sample(true,300) → LongHold
TEST(WakeGate, ASecondPressAfterTheDebounceIsADoubleClick)
                                                          // g(kDouble,300); feed(true,20,100); feed(false,110,130) → false; sample(true,140) → true; DoubleClick
TEST(WakeGate, ASecondPressInsideTheDebounceIsABounce)    // g(kDouble,300); feed(true,20,100); sample(false,110); sample(true,130) → false; feed(true,140,290) → false; sample(true,300) → LongHold
TEST(WakeGate, NoSecondPressInsideTheWindowIsRefused)     // g(kDouble,300); feed(true,20,100); feed(false,110,400) → false; sample(false,410) → true; NoSecondPress
TEST(WakeGate, AnOriginCountsTheHoldFromThere)            // g(kLongOnly,300,0,5000); sample(true,5000) → false; feed(true,5010,5290) → false; sample(true,5300) → LongHold, decidedAtMs 5300
                                                          // and g0(kLongOnly,300) (origin 0): sample(true,5000) → true, LongHold at once
TEST(WakeGate, VerdictsKeepTheirStoredValues)             // static_cast<int>: NotPressed 0, ShortPress 1, LongHold 2, DoubleClick 3, ReleasedEarly 4, NoSecondPress 5
```

- [ ] **Step 2: Run the tests and watch them fail.**
  - Run: `cmake -S test -B build/test -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build/test --target WakeGateTest`
  - Expected: a compile error, `WakeGate.h: No such file or directory`.
- [ ] **Step 3: Implement `WakeGate` in `lib/hal/WakeGate.h`**, header-only, moving the constants and their comments out of `verifyPowerButtonWakeup`.
- [ ] **Step 4: Run the tests and watch them pass.**
  - Run: `cmake --build build/test --target WakeGateTest && ctest --test-dir build/test -R WakeGate --output-on-failure`
  - Expected: 11/11 pass.
- [ ] **Step 5: Run `verifyPowerButtonWakeup` on the stepper.**
  - Keep the call order: `configurePowerPin()`, then `WakeGate gate(gestures, requiredDurationMs, heldBeforeAppMs, pressSeenAtMs)`.
  - Then `while (!gate.sample(powerPinPressed(), millis())) delay(WakeGate::POLL_INTERVAL_MS);`.
  - Build the `WakeCheck` from the gate, stamping through the existing saturating `stamp`.
  - Replace the nested `WakeGestures` and `WakeVerdict` in `HalGPIO.h` with the aliases.
  - `setup()`'s call (`src/main.cpp:1433-1435`) does not change.
- [ ] **Step 6: Build the firmware.**
  - Run: `PLATFORMIO_CORE_DIR='C:\pc3' flock C:/tmp/pio-c3.lock "$HOME/.platformio/penv/Scripts/pio.exe" run -e default` (in the background).
  - Expected: `SUCCESS`. Note the `RAM:` and `Flash:` lines.
- [ ] **Step 7: Commit.** `git add lib/hal/WakeGate.h lib/hal/HalGPIO.h lib/hal/HalGPIO.cpp test/wake_gate test/CMakeLists.txt` then `git commit -m "refactor(hal): the wake gate's classification as a pure stepper, with a press origin"`.

### Task 2: FreshPress, a press that began after the sleep gesture ended

**Files:**
- Modify: `lib/hal/WakeGate.h` (append)
- Modify: `test/wake_gate/WakeGateTest.cpp` (append)

**Interfaces:**
- Produces:

```cpp
// Which press of the power button is new. With the pin released at the start, any press is new. Otherwise a press is
// new only after the pin was seen released for RELEASE_STABLE_MS without a break, so the hold that started a sleep and
// its release bounce do not count. Once armed it stays armed. A caller whose press the gate refused starts a new
// FreshPress(false).
class FreshPress {
 public:
  static constexpr unsigned long RELEASE_STABLE_MS = 200;  // serviceBootPowerRelease()'s window (src/main.cpp)
  constexpr explicit FreshPress(bool releasedAtStart);
  bool sample(bool pressed, unsigned long nowMs);  // true: the pin is pressed and the press is new
};
```

- [ ] **Step 1: Write the failing tests.**

```cpp
TEST(FreshPress, ReleasedAtTheStartAnyPressIsNew)    // p(true); sample(true,0) → true
TEST(FreshPress, HeldAtTheStartTheHoldIsNotNew)       // p(false); every sample(true, 0..1000 step 10) → false
TEST(FreshPress, AReleaseShorterThanTheWindowDoesNotArm)
                                                      // p(false); sample(true,0); released 10..190 → false; sample(true,200) → false
TEST(FreshPress, AStableReleaseArmsIt)                // p(false); sample(true,0); released 10..210; sample(true,220) → true
TEST(FreshPress, ABounceRestartsTheWindow)            // p(false); released 10..100; sample(true,110) → false; released 120..310;
                                                      // sample(true,315) → false; released 320..520; sample(true,530) → true
TEST(FreshPress, OnceArmedEveryPressIsNew)            // p(true); sample(true,0) → true; sample(false,10) → false; sample(true,20) → true
TEST(FreshPress, AReleaseAfterARefusalArmsItAgain)    // p = FreshPress(false) (the caller's reset after a refusal);
                                                      // released 0..200; sample(true,210) → true
```

- [ ] **Step 2: Run the tests and watch them fail.**
  - Run: `cmake --build build/test --target WakeGateTest`
  - Expected: a compile error, `'FreshPress' was not declared in this scope`.
- [ ] **Step 3: Implement `FreshPress`.**
  - State: `armed_`, `releasing_` and `releasedSince_`. 0 is a valid sample time, so it cannot double as "no release yet".
  - A released sample starts the window or arms once `now - releasedSince_ >= RELEASE_STABLE_MS`.
  - A pressed sample before that resets the window.
- [ ] **Step 4: Run the tests and watch them pass.**
  - Run: `ctest --test-dir build/test -R WakeGate --output-on-failure`
  - Expected: 18/18 pass.
- [ ] **Step 5: Commit.** `git commit -am "feat(hal): FreshPress, a power press that began after the last one ended"`.

### Task 3: `plugin_events::drain` takes a stop check

**Files:**
- Modify: `src/util/PluginEvents.h:38-47`
- Modify: `src/util/PluginEvents.cpp:333-421`

**Interfaces:**
- Produces:
  - `DrainResult drain(GfxRenderer* renderer, size_t maxEvents = 4, bool (*stop)() = nullptr);`
  - `DrainResult` gains `bool stopped = false;`: `stop()` ended the drain before a request, and the rest waits in the queue.

How it works:

- `stop` is called before each `deliverLine`. When it returns true, `stopped` is set and the line is treated as `Kept` (`stalled = true`), so the outbox is rewritten from that line exactly as today.
- The outer loop ends after that plugin's rewrite. Later plugins are not read.
- The two existing callers (`main.cpp:765,772`, `WifiSelectionActivity.cpp:1443`) pass nothing and behave as before.

- [ ] **Step 1: Ruling (record it in the ledger):**
  - The ruling: no host test. `drain()` needs the card and the network, and no host test covers `PluginEvents.cpp`.
  - Where it is tested instead: Task 5, X3 case 5.
  - Cost if wrong: a stop that loses or repeats an event would show only on a device.
- [ ] **Step 2: Implement it**, and document `stop` and `stopped` in `PluginEvents.h` in the style of the other comments there.
- [ ] **Step 3: Build.**
  - Run the Task 1 build command.
  - Expected: `SUCCESS`.
- [ ] **Step 4: Commit.** `git commit -am "feat(plugins): a drain can be stopped before its next request"`.

### Task 4: The events boot watches the power button and wakes

**Files:**
- Modify: `src/main.cpp`:
  - RTC flags near `:267`;
  - `joinForSleepEvents` at `:729`;
  - `deliverSleepPluginEvents` at `:772`;
  - `sendSleepEventsThenSleep` at `:797`;
  - `enterDeepSleep` at `:942-948`;
  - `setup()`'s read-and-clear at `:1535-1540` and the dispatch at `:1871-1873`;
  - move `wakeGestureFromSettings` (`:1307`) above `sendSleepEventsThenSleep`.
- Modify: `docs/sd-plugins.md:419-426` ("X3 and X4")

**Interfaces:**
- Consumes:
  - from Task 1, `gpio.verifyPowerButtonWakeup(gestures, requiredMs, heldBeforeAppMs, pressSeenAtMs)`;
  - from Task 2, `FreshPress`;
  - from Task 3, `drain(renderer, maxEvents, stop)` and `DrainResult::stopped`.
- Produces (file-local in `main.cpp`):
  - `enum class SleepJoin : uint8_t { Connected, Failed, Woken };`
  - `static SleepJoin joinForSleepEvents(const WifiCredential& cred, bool (*wakePressed)() = nullptr);`
  - `static bool sleepEventsWakePress();`
  - `static void sendSleepEventsThenSleep(bool fromTimeout, bool powerReleasedAtRestart);`

Decisions:

- **RTC flag.** Add `RTC_NOINIT_ATTR uint32_t sleepEventsPowerReleased;` and `constexpr uint32_t SLEEP_EVENTS_POWER_RELEASED = 0x5E0E5E10;`.
  - `enterDeepSleep` sets it from `HalGPIO::powerPinPressed()` just before it arms `SILENT_REBOOT_TARGET_SLEEP_SEND_EVENTS(_TIMEOUT)`.
  - `setup()` reads and clears it next to `sleepEventsSent`. It counts only on a silent reboot; any other value means "may still be held".
- **The watch.** A file-static `FreshPress sleepEventsPress{false}`. `sleepEventsWakePress()` works like this:
  1. It samples the pin. A new press goes to `verifyPowerButtonWakeup(wakeGestureFromSettings(), wakeHoldFor(0).requiredMs, wakeHoldFor(0).heldBeforeAppMs, millis())`.
  2. An accepted verdict returns true and keeps the verdict for the wake's log line.
  3. A refused one logs `PEVT` "power press refused during the events boot (<verdict>)", resets `sleepEventsPress = FreshPress(false)`, and returns false.
- **Where it is called:**
  - First, the press this boot's own gate already judged: `powerReleasedAtRestart && BootDiag::wakeCheck().accepted()` wakes at once.
  - Every pass of the join loop. The loop now polls every `WakeGate::POLL_INTERVAL_MS` (10 ms), not 100 ms, so a click shorter than 100 ms is not missed (Review Focus 3). It still feeds the watchdog each pass.
  - As `drain`'s stop check.
  - Once more after the drain, before the restart into the sleep.
- **The wake.**
  1. Wi-Fi goes off.
  2. One `LOG_INF("PEVT", "power press (%s) during the events boot: waking; the queue waits for the next connection", verdict)`.
  3. `restartKeepingFlashArea()` with nothing armed: `setup()` has already cleared `silentRebootMagic`, so the next boot is a plain software reset. It routes as `Splash`, `QuickResume` or `ReaderResume` from what the first pass saved, and arms `bootPowerReleasePending` for the still-held press.
- **The S3 path.** `deliverSleepPluginEvents` calls `joinForSleepEvents(*cred) == SleepJoin::Connected`: no watch, as before.

- [ ] **Step 1: Ruling (record it in the ledger):**
  - The ruling: `main.cpp` has no host seam. The press rules are the host-tested `WakeGate` and `FreshPress`. The wiring is tested by Task 5's device cases 1–5.
  - Cost if wrong: a wiring fault shows only on a device.
- [ ] **Step 2: Implement the decisions above.**
- [ ] **Step 3: Update `docs/sd-plugins.md`, "X3 and X4".**
  - Add one sentence: a power press there that the wake gesture accepts wakes the reader as from sleep, and the queue waits for the next connection.
  - Add one more: a press made and let go while a request is in flight is not seen.
- [ ] **Step 4: Build.**
  - Run the Task 1 build command for `default`, then again with `-e gh_release`.
  - Expected: `SUCCESS` both times.
- [ ] **Step 5: Run the whole host suite.**
  - Run: `cmake --build build/test -j 8 -- -k 0; ctest --test-dir build/test --output-on-failure -j4`
  - Expected: `100% tests passed`, with only the known Windows-only exclusions from the dev-tool-locations memory.
- [ ] **Step 6: Commit.** `git commit -am "fix(sleep): a power press during the sleep-events boot wakes the reader"`.

### Task 5: Device gate and PR 1

**Files:** none in the tree. Logs go to the X3 gate kit (`~/.local/state/witchhunt-device-backups/`), in a new dated folder.

- [ ] **Step 1: Get the devices and the image ready.**
  - Message the live peers.
  - On the X3, check the MAC and otadata, then write the `default` image to app1 (0x650000). Record the build's git SHA.
  - Set `koSyncOnBookClose=0`.
  - Capture the serial log across each sleep. devctl closes at `SLEEP_OK`, so keep a log session open through the events boot.
- [ ] **Step 2: Run the X3 cases, watched by the maintainer.** The last saved network is out of range, as in the 2026-12-04 runs, except in case 5.
  1. Put the reader to sleep from a book, then hold power about 0.5 s during the join, before the USB disconnect sound. Expected: it wakes to the page, and the log has the wake line. Repeat from Home; expected: Home.
  2. Sleep by holding power, keep holding until after the restart (about 3 s), then let go. Expected: no wake; the disconnect sound comes as today.
  3. With long-hold wake only (Short Power not set to Sleep), tap briefly during the join. Expected: no wake, and the log says `refused (released-early)`. Then hold during the same join. Expected: it wakes.
  4. Set Double Power to Sleep, then double-click quickly during the join. Expected: it wakes. Restore the setting.
  5. With the last network in range, hold power while the log shows a plugin request going out. Expected: it wakes after that request. The next sleep's log shows the rest of the queue sent.
- [ ] **Step 3: Run the X4 (COM4) case, watched.** Case 1 from a book. Then compare the time on Home with the PC's time (Review Focus 5).
- [ ] **Step 4: Restore the devices.**
  - X3: master in app1, `koSyncOnBookClose=1`, and any changed settings back.
  - X4: its previous image.
  - Write each case's result to the ledger.
- [ ] **Step 5: Open PR 1.**
  - Compare sizes from the `RAM:` and `Flash:` lines of `default` and `gh_release` against a master build in the same worktree.
  - Run `bin/clang-format-fix -g`, then push and open the PR (`fix(sleep): ...`, about 2–4 KB): what, why (the "power works every second time" finding), how it was verified, the cost, and open points (PR 2 to follow).
  - Run `gh pr checks`.

---

## Phase 2: PR 2, fail fast, back-off and the notice

Starts after PR 1 merges, on `fix/sleep-join-backoff` from `origin/master` in a new worktree.

### Review Focus (PR 2)

- **The clock behind the last try** (an RTC reset, or a time zone moved). Expected: the join is due rather than skipped for hours. Test: Task 7, `AClockBehindTheLastTryIsDue`.
- **The last try made without a trusted clock, and a trusted clock now.** Expected: due. Test: Task 7, `ALastTryWithoutAClockIsDueOnceTheClockIsTrusted`.
- **A notice pending when a later join succeeds.** Expected: no stale popup. Test: Task 7, `ASuccessClearsTheNotice`.
- **A wake whose first frame comes more than 5 s after the first loop pass** (a chapter laid out again). Expected: the notice is not lost; it is shown at a later boot. Test: Task 9, Step 4 (the NVS flag is cleared only once painted).

### Task 6: Measure how fast the X3 reports a missing network

**Files:** a test build only; nothing is committed.

- [ ] **Step 1: Build a test image.** It logs each `WiFi.status()` change in `joinForSleepEvents` with `millis()` since `WiFi.begin`.
- [ ] **Step 2: Run the join on the X3.** Five sleeps with the last network out of range, and five with it in range. Record each status and when it came.
- [ ] **Step 3: Rule, and record the ruling in the ledger.**
  - Fail fast on a status only if it never appeared in the in-range joins and appeared in every out-of-range join within 10 s.
  - Otherwise drop fail-fast from PR 2. The back-off and the notice stand alone.

### Task 7: The back-off policy, pure

**Files:**
- Modify: `src/util/PluginEventCore.h`, `src/util/PluginEventCore.cpp`
- Test: `test/plugin_events/PluginEventCoreTest.cpp`

**Interfaces:**
- Produces:

```cpp
// The sleep join's record (kept in NVS by PluginEvents.cpp).
struct SleepJoinRecord {
  uint8_t failures = 0;        // failed sleep joins in a row
  int64_t lastTryEpoch = 0;    // trusted clock at the last try; 0: not known
  uint8_t skipped = 0;         // sleeps passed over since the last try (saturates at 255)
  bool noticePending = false;  // set by the 3rd failure in a row; cleared once painted, by a success, or by a drain
};
inline constexpr uint8_t kSleepJoinFailuresBeforeBackoff = 3;
inline constexpr int64_t kSleepJoinBackoffSeconds = 3600;
inline constexpr uint8_t kSleepJoinBackoffSleeps = 10;
bool sleepJoinDue(const SleepJoinRecord& r, int64_t trustedNow);  // trustedNow 0: no trusted clock
SleepJoinRecord afterSleepJoin(SleepJoinRecord r, bool joined, int64_t trustedNow);
SleepJoinRecord afterSleepJoinSkipped(SleepJoinRecord r);
SleepJoinRecord afterDrain(SleepJoinRecord r);
```

- [ ] **Step 1: Write the failing tests.**

```cpp
TEST(SleepJoinBackoff, DueWhileUnderThreeFailures)       // failures 0,1,2 with lastTry = now: due
TEST(SleepJoinBackoff, TheThirdFailureSetsTheNotice)     // 3× afterSleepJoin(false,T): failures 3, noticePending; a 4th
                                                         // after the notice was cleared leaves it cleared
TEST(SleepJoinBackoff, BackedOffForAnHour)                // failures 3, lastTry T: T+3599 not due; T+3600 due
TEST(SleepJoinBackoff, WithoutAClockEveryTenthSleep)      // failures 3, trustedNow 0: skipped 0..8 not due; skipped 9 due
TEST(SleepJoinBackoff, AClockBehindTheLastTryIsDue)       // lastTry T, trustedNow T-60: due
TEST(SleepJoinBackoff, ALastTryWithoutAClockIsDueOnceTheClockIsTrusted)  // lastTry 0, trustedNow T: due
TEST(SleepJoinBackoff, ATryRecordsItsTimeAndClearsSkipped)  // afterSleepJoin(false,T): lastTry T, skipped 0
TEST(SleepJoinBackoff, ASuccessClearsTheNotice)           // pending notice, afterSleepJoin(true,T): failures 0, skipped 0, no notice
TEST(SleepJoinBackoff, ADrainResetsEverything)            // afterDrain: failures 0, skipped 0, no notice
TEST(SleepJoinBackoff, SkippedSaturates)                  // skipped 255 → afterSleepJoinSkipped → 255
```

- [ ] **Step 2: Run them and watch them fail.**
  - Run: `cmake --build build/test --target PluginEventsTest`
  - Expected: a compile error, `'SleepJoinRecord' was not declared`.
- [ ] **Step 3: Implement the four functions.**
- [ ] **Step 4: Run them and watch them pass.**
  - Run: `ctest --test-dir build/test -R PluginEvents --output-on-failure`
  - Expected: all pass.
- [ ] **Step 5: Commit.** `git commit -am "feat(plugins): the sleep join's back-off policy"`.

### Task 8: The record in NVS, the back-off in the sleep, and fail fast

**Files:**
- Modify: `src/util/PluginEvents.h`, `src/util/PluginEvents.cpp`
- Modify: `src/main.cpp` (`sleepEventsNetwork`, `joinForSleepEvents`, `deliverSleepPluginEvents`, `sendSleepEventsThenSleep`)

**Interfaces:**
- Consumes: Task 7's functions, and `SleepJoin` from Task 4.
- Produces, in `plugin_events`:
  - `bool sleepJoinDue();`
  - `void noteSleepJoin(bool joined);`
  - `void noteSleepJoinSkipped();`
  - `bool sleepJoinNoticePending();`
  - `void clearSleepJoinNotice();`

Decisions:

- **Storage.** `Preferences`, namespace `"pevt_join"`, keys `fails`, `last`, `skip` and `notice`. A save writes only what changed.
- **`sleepEventsNetwork()`.** When a credential is found and `!sleepJoinDue()`, it calls `noteSleepJoinSkipped()`, logs `PEVT` "sleep join backed off after N failures", and returns null.
  - On the C3s the first pass decides, so the events boot never starts and the sleep goes straight down.
  - The events boot's own call finds it due, as the first pass did.
- **`noteSleepJoin(result == Connected)`** comes after every sleep join that ends `Connected` or `Failed`. A `Woken` join is not a try.
- **`drain()`** applies `afterDrain` first.
- **Fail fast.** If Task 6 kept it, `joinForSleepEvents` returns `Failed` on the status or statuses Task 6 named. The log line names the status.

- [ ] **Step 1: Ruling (record it in the ledger):**
  - The ruling: no host test here. The policy is host-tested in Task 7; this is NVS and Wi-Fi wiring.
  - Where it is tested instead: Task 10's device cases.
- [ ] **Step 2: Implement it, then build** `default` and `gh_release`. Expected: `SUCCESS`.
- [ ] **Step 3: Commit.** `git commit -am "feat(sleep): sleep joins back off after 3 failures in a row"`, and a separate `fix(sleep): the sleep join gives up when Wi-Fi reports the network missing` if fail-fast stayed.

### Task 9: The notice

**Files:**
- Modify: `src/util/ToggleNoticeGate.h`, `test/toggle_notice/ToggleNoticeGateTest.cpp`
- Modify: `src/util/ToggleNotice.h`, `src/util/ToggleNotice.cpp`, `src/main.cpp` (the loop, beside `ToggleNotice::service`)
- Modify: `lib/I18n/translations/*.yaml`

**Interfaces:**
- Produces:
  - `ToggleNoticeGate::Shown` gains `bool untilNextFrame = false;`. With it set, `clear()` never returns `Redraw`: the message stays until a frame draws over it.
  - `void ToggleNotice::showMessage(const char* text, bool afterFrame, void (*onShown)() = nullptr);`. It copies the text into a 192-byte buffer, paints it as `show()` does, and sets `untilNextFrame`. `onShown` runs once it is painted.
  - The string `STR_SLEEP_JOIN_FAILED`. The English is "Plugin events could not reach %s at the last 3 sleeps. Sleep tries once an hour until it can."; the builder may refine the wording.

- [ ] **Step 1: Write the failing test.** `TEST(ToggleNoticeGate, AMessageUntilTheNextFrameIsNotTakenDown)`: `Shown{.untilNextFrame=true}` at 1000; `clear` at 1000 + kShowMs + 10000 with the same counts gives `Keep`; with renderPasses + 1 it gives `Gone`.
- [ ] **Step 2: Run it and watch it fail.** Expected: a compile error, no member `untilNextFrame`.
- [ ] **Step 3: Implement the gate change.** Run the test; expected: it passes.
- [ ] **Step 4: Wire it into `main.cpp`.**
  - On the first `loop()` pass, after `activityManager.loop()`: if `plugin_events::sleepJoinNoticePending()`, call `showMessage(<formatted with WIFI_STORE.getLastConnectedSsid()>, /*afterFrame=*/true, plugin_events::clearSleepJoinNotice)`.
  - The flag is cleared only once the message is painted, so a dropped message comes back at the next boot.
- [ ] **Step 5: Add the translations.**
  - Add the string to `english.yaml`, then to the other 22 languages: CrossPoint's strings first, machine translation otherwise (the i18n conventions memory).
  - Run `gen_i18n.py --packs` for the card packs as `docs/i18n.md` says.
- [ ] **Step 6: Build and run the whole host suite.** Expected: `SUCCESS` and `100% tests passed`.
- [ ] **Step 7: Commit.** `git commit -am "feat(sleep): one notice after 3 failed sleep joins in a row"`.

### Task 10: Docs, device gate and PR 2

- [ ] **Step 1: Update `docs/sd-plugins.md`, "When it is sent".**
  - The join gives up when Wi-Fi reports the network missing (if Task 6 kept fail-fast).
  - After 3 failures in a row it tries once an hour (every 10th sleep without a trusted clock), until a join or any connection's drain succeeds.
  - One notice names the network.
- [ ] **Step 2: Run the X3, watched, with the last network out of range** (the Phase 1 device rules apply).
  - Case 4: three sleeps, then a wake. Expected: one popup. The next sleep reaches deep sleep in about 2 s (log: "backed off").
  - Case 5: the time to give up, from the log.
  - Case 1 again: a regression check.
- [ ] **Step 3: Restore the X3 as in Task 5, then open PR 2** as in Task 5, Step 5.
