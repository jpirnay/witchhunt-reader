# Wi-Fi Joins Give Up on a Missing Network Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** The picker's auto-connect, the KOReader background sync and the sleep join stop a join at the third "network not found" report in a row, instead of waiting out their timeouts.

**Architecture:** A pure counter (`wifi_join::MissTally`, header-only, host-tested) counts reason-201 reports per numbered join. A thin device wrapper (`WifiJoinWatch`) registers the disconnect handler for one join and asks the counter. The three join sites use the wrapper.

**Tech Stack:** C++20, Arduino-ESP32 `WiFi.onEvent`, GoogleTest host suite.

**Spec:** `docs/superpowers/specs/2026-12-07-wifi-join-fail-fast-design.md`

## Global Constraints

- The third report in a row gives up (`MISSING_AFTER_REPORTS = 3`).
- Reason 201 counts. Reasons 36 (`STA_LEAVING`) and 8 (`ASSOC_LEAVE`) leave the count as it is. Every other reason resets it to 0.
- The picker gives up early only in `AUTO_CONNECTING`, and only before the first link. A picked network and the auto-cycle keep their timeouts.
- The timeouts stay: the picker's 15 s and 5 s, the worker's 10 s and 6 s, the sleep join's 10 s.
- No floating point. Log with `LOG_INF`/`LOG_DBG`. No new user-facing strings.

## Review Focus

- A report from a handler left over from an earlier join must not count toward a newer join. Covered by `AReportForAnEarlierJoinIsIgnored`.
- A join that has given up and is then asked again (the sleep join's log after the loop) must still answer `true`. Covered by `AnsweredAfterTheReportsStop`.
- The picker after its first link: the mesh move's pinned scan can report 201 while the network is there. `stop()` at the first link; checked by reading the X3 picker log, where a link must never be followed by "not found".
- A present network missed once or twice, then joined: the count resets on any AP reply, and success comes before the third report. Covered by `TwoMissesThenAnAnswerStartsOver`. Device: 5 in-range auto-connects.
- The worker's `WiFi.disconnect(false)` after an early give-up while the core's retry is in flight. This is the same path as today's timeout, which also lands mid-retry (reports every ~1.94 s). Not changed.

---

### Task 1: MissTally, the host-tested counter

**Files:**
- Create: `src/network/WifiJoinTally.h`
- Create: `test/wifi_join_tally/CMakeLists.txt`, `test/wifi_join_tally/WifiJoinTallyTest.cpp`
- Modify: `test/CMakeLists.txt` (`add_subdirectory(wifi_join_tally)` after `wifi_network_edit`)

**Interfaces:**
- Produces, in `namespace wifi_join`:
  - `inline constexpr uint8_t REASON_ASSOC_LEAVE = 8, REASON_STA_LEAVING = 36, REASON_NO_AP_FOUND = 201; inline constexpr uint8_t MISSING_AFTER_REPORTS = 3;`
  - `class MissTally { public: uint32_t begin(); void report(uint32_t join, uint8_t reason); bool missing(uint32_t join) const; };`
  - `begin()` returns a new join number, never 0, and restarts the count. `report()` comes from the Wi-Fi event task and is ignored unless `join` is the latest begun. `missing()` is true when the latest join is `join` and its count has reached `MISSING_AFTER_REPORTS`.
  - State: `std::atomic<uint32_t>` for the latest join and `std::atomic<uint8_t>` for the count, saturating at 255.

- [ ] **Step 1: Write the failing tests** (`WifiJoinTallyTest`)
  - `NoReportNoVerdict`: `j = t.begin()` → `EXPECT_FALSE(t.missing(j))`.
  - `ThirdReportGivesUp`: two 201 reports → false; a third → true.
  - `LeavingReasonsKeepTheCount`: 201, 36, 201, 8, 201 → true.
  - `TwoMissesThenAnAnswerStartsOver`: 201, 201, 15 (4-way handshake timeout), 201, 201 → false; one more 201 → true.
  - `OtherReasonsNeverCount`: 200, 202, 203, 204, 2, 210, 211, three times each → false.
  - `AReportForAnEarlierJoinIsIgnored`: `a = begin(); b = begin();` three `report(a, 201)` → `missing(b)` false and `missing(a)` false.
  - `ANewJoinStartsAtZero`: three 201 for `a`, then `b = begin()` → `missing(b)` false.
  - `JoinZeroIsNoJoin`: `report(0, 201)` ×3 → `missing(0)` false; `begin()` never returns 0.
  - `AnsweredAfterTheReportsStop`: three 201 → `missing(j)` stays true on repeated asks.
- [ ] **Step 2: Build and run.** `cmake --build build/test --target WifiJoinTallyTest` fails to compile: there is no `WifiJoinTally.h` yet.
- [ ] **Step 3: Implement `MissTally` in `src/network/WifiJoinTally.h`.** Header-only, with no Arduino or Wi-Fi includes. The comment cites the evidence (X3 report intervals; the findings doc's in-range misses).
- [ ] **Step 4: Run.** `ctest --test-dir build/test -R WifiJoinTally --output-on-failure`. Expected: 9/9 pass.
- [ ] **Step 5: Commit** `feat(wifi): count a join's network-not-found reports`.

### Task 2: WifiJoinWatch, with the sleep join moved onto it

**Files:**
- Create: `src/network/WifiJoinWatch.h`, `src/network/WifiJoinWatch.cpp`
- Modify: `src/main.cpp:765-812` (`joinForSleepEvents`, `sleepJoinNetworkMissing`)
- Modify: `docs/sd-plugins.md:424-425`, `RELEASE_NOTES.md` (2.56's plugin-sleep line: "about 2.4 s … asleep 8 s")

**Interfaces:**
- Consumes: `wifi_join::MissTally`, `MISSING_AFTER_REPORTS`.
- Produces: `class WifiJoinWatch { public: void start(); void stop(); bool networkMissing() const; ~WifiJoinWatch(); };` (non-copyable).
  - `start()` begins a new join on a file-static `MissTally` and registers an `ARDUINO_EVENT_WIFI_STA_DISCONNECTED` handler. The handler is a lambda that captures the join number by value and passes `info.wifi_sta_disconnected.reason`.
  - `stop()` removes the handler and forgets the join, so `networkMissing()` is false from then on. The destructor calls `stop()`.
  - The .cpp has `static_assert(wifi_join::REASON_NO_AP_FOUND == WIFI_REASON_NO_AP_FOUND)`, and the same for 8 and 36.

- [ ] **Step 1: Write `WifiJoinWatch`.** There is no host seam for `WiFi.onEvent`: the counting is Task 1's tests and the wiring is Task 5's device runs.
- [ ] **Step 2: Move `joinForSleepEvents` onto it.**
  - Remove `sleepJoinNetworkMissing` and its `onEvent`/`removeEvent`.
  - Break on `watch.networkMissing()`, and read it into a local before `watch.stop()` for the log.
  - The log becomes `"%s not found after %u sweeps (+%lu ms): events wait for the next connection"`.
  - The comment states the third-report rule and why (present networks miss sweeps: network-stack-findings.md).
- [ ] **Step 3: Docs.**
  - sd-plugins.md: "gives up after Wi-Fi reports the network missing three times in a row (about 7 s on the X3)".
  - RELEASE_NOTES.md: the 2.56 line becomes "after about 7 s instead of waiting 10". The X3 asleep time is filled in from Task 5's run, or the clause is dropped if it isn't measured.
- [ ] **Step 4: Build** `pio run -e default` (C3 lock, background). Expected: SUCCESS.
- [ ] **Step 5: Commit** `fix(sleep): the sleep join gives up at the third missing-network report`. A separate commit adds `WifiJoinWatch`: `feat(wifi): a watch for one join's missing-network reports`.

### Task 3: The picker's auto-connect

**Files:**
- Modify: `src/activities/network/WifiSelectionActivity.h` (member `WifiJoinWatch joinWatch;`, include)
- Modify: `src/activities/network/WifiSelectionActivity.cpp`: `issueWifiBegin()` (~702), `checkConnectionStatus()` (~779-923), `abandonConnectAttempt()` (~929)

**Interfaces:**
- Consumes: `WifiJoinWatch::start/stop/networkMissing`.

- [ ] **Step 1: `issueWifiBegin()`** calls `joinWatch.start()` when `state == WifiSelectionState::AUTO_CONNECTING`, and `joinWatch.stop()` otherwise.
- [ ] **Step 2: `checkConnectionStatus()`.**
  - First line of the `WL_CONNECTED` branch: `joinWatch.stop()`.
  - The failure test becomes `status == WL_CONNECT_FAILED || status == WL_NO_SSID_AVAIL || missing`, where `missing = joinWatch.networkMissing()` is read before.
  - When `missing`: `LOG_INF("WIFI", "%s not found after %u sweeps (+%lu ms)", ...)`.
  - The existing `AUTO_CONNECTING` arm then scans and cycles. `STR_ERROR_NETWORK_NOT_FOUND` is unreachable from `missing`, which is never true outside `AUTO_CONNECTING`.
- [ ] **Step 3: `abandonConnectAttempt()`** calls `joinWatch.stop()`.
- [ ] **Step 4: Build** with Task 4 in one `default` build.
- [ ] **Step 5: Commit** `fix(wifi): the picker's auto-connect gives up on a missing network`.

### Task 4: The KOReader background sync

**Files:**
- Modify: `src/activities/reader/KOReaderSyncWorker.cpp:53-96` (`connectToSavedNetwork`)

- [ ] **Step 1: The wait loop.**
  - Start a `WifiJoinWatch` before `WiFi.begin`.
  - The loop ends on `watch.networkMissing()` too.
  - On failure, log `"%s not found after %u sweeps (+%lu ms)"` or today's "timed out", then stop the watch.
  - The rest is unchanged.
- [ ] **Step 2: Build** `pio run -e default` (Tasks 3 and 4 together). The worker compiles only under `CROSSPOINT_KOREADER_AUTOSYNC`, so the S3 compile is CI's.
- [ ] **Step 3: Commit** `fix(kosync): the background sync gives up on a missing network`.

### Task 5: Device runs, final builds, PR

- [ ] **Step 1: Test hook, never committed.**
  - In `WifiCredentialStore::loadFromFile()`: when `/test/last-ssid.txt` exists, its first line replaces `lastConnectedSsid` in memory.
  - Build `default` with the hook. Flash the X3's app1 (`x3-app1.sh`) and put the web bundle.
- [ ] **Step 2: X3, absent network** (the hook names `lumpy`).
  - Picker: File Transfer's join (`ACT:FILE_TRANSFER`) logs `lumpy not found after 3 sweeps (+~5800 ms)`, then the scan, then `Connected to PYSY`.
  - Sleep join: `not found after 3 sweeps (+~7300 ms)`. Record the time from the sleep command to deep sleep.
- [ ] **Step 3: X3, in range** (hook file removed). 5 picker auto-connects to PYSY: each `Connected to PYSY`, no "not found". Record any 201 reports.
- [ ] **Step 4: Background sync.** If the owner connects an S3 board (Murphy), build `murphy` with the hook and run one autosync with lumpy. Otherwise the PR names it as not run.
- [ ] **Step 5: Finish.**
  - Remove the hook.
  - Run the full host suite (default TMPDIR).
  - Build `default` + `gh_release` on the clean tree.
  - Flash master back to the X3? It stays on test builds (owner), so no.
  - Push, open the PR, and post the CI sizes.
