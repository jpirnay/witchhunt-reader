# Refresh policy PR 1: the X3's HALF is the plain `_half` (implementation plan)

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** On the X3 (UC8253), a HALF is the 433-462 ms plain `_half` from every entry point. The 2.2 s full sync stays
only where it is asked for: sleep screens, Screen Repair, and the first refresh after `begin()`.

**Architecture:**
- `HalDisplay::armSettleFor` today turns every HALF through `displayBuffer`/`refreshDisplay` into the SDK's
  `requestResync(1)`, which the X3 driver runs as `_full` + `_normal` pass + `_fast` settle.
- After this PR it arms that request in two cases only:
  - a caller asked for it (`GfxRenderer::requestPanelSync()`);
  - the frame is a HALF and the first refresh since `begin()`. There the driver runs its full sync anyway, so the
    wake's and boot's `_normal` pass stays as today. PR 5 decides whether it can go.
- The decision is a pure `constexpr` function, so a host test pins it.

**Tech stack:** C++20 firmware (PlatformIO, ESP32-C3/S3), GoogleTest host suite under CMake.

**Spec:** `docs/superpowers/specs/2026-12-02-refresh-policy-design.md`, sections 6.4 and 8 (PR 1).

**Branch:** rename this worktree's branch: `git branch -m docs/refresh-policy-design fix/x3-half-clean`. PR 1 carries
the spec, both plans and this code. Worktree: `C:/tmp/wt-refresh-policy`. Run `git submodule update --init
freeink-sdk` once, because the SDK is not checked out in the worktree yet.

## Global Constraints

- No board-name check in the new code. The settle stays keyed on `HalCapabilities::panelNeedsHalfRefreshSettle()`
  (UC8253 controller).
- `3a7e90cf4`'s order is kept wherever a request is armed: `einkDisplay.finishDisplayAsync()` first, then
  `einkDisplay.requestResync(n)`.
- Murphy's UC8253 driver ignores `requestResync`, so nothing changes there. No other panel arms a settle.
- Logs: `LOG_DBG("DISP", ...)`; comments say why, not what.
- Format with `bin/clang-format-fix -g`, and use `clang-format-21 -style=file -i` for new files.
- Commits: `type(scope): summary`, lowercase, imperative, no AI trailers.

## Review Focus

1. **A requested sync left pending when the next ship is `triggerDisplay`.** A sync request must not leak onto a later
   unrelated refresh.
   - Callers request immediately before a `displayBuffer`, which consumes it.
   - Task 1's test pins that a request survives only until the next `displayBuffer`/`refreshDisplay`, as today's
     `pendingX3SettlePasses` does.
   - Task 2 checks that every caller is followed by `displayBuffer`.
2. **The wake paint.** On the X3 the wake ships `displayBuffer(HALF)` (`main.cpp`, Quick Resume branch). It must
   still run `X3_DRF_full` with one `_normal` pass. Pinned by the first-since-begin rule, Task 1 test
   `HalfAfterBeginKeepsOnePass`, and the device check in Task 3.
3. **A FAST first after `begin()`.** It must not gain a `_normal` pass (today: 0). Test `FastAfterBeginArmsNothing`.
4. **Sleep in Dark Mode.** The sleep HALF after `setInverted` must keep its full sync. `setInverted` arms the SDK
   directly, and that stays. Device check in Task 3.
5. **TXT first open after the Indexing popup** (`3a7e90cf4`'s case). It becomes a `_half`. The bank log alone does
   not prove it is clean, so the user looks at it: Task 3 photographs it.

---

### Task 1: The settle decision and the sync request

**Files:**
- Create: `lib/hal/HalfSettlePlan.h`
- Modify: `lib/hal/HalDisplay.h` (around `requestResync`, `pendingX3SettlePasses`, `armSettleFor`)
- Modify: `lib/hal/HalDisplay.cpp` (`armSettleFor` ~201-212, `requestResync` ~214-218, `begin` ~155-163)
- Modify: `lib/GfxRenderer/GfxRenderer.h` (next to `syncWriteBufferFromDisplayed`)
- Test: `test/half_settle_plan/HalfSettlePlanTest.cpp`, `test/half_settle_plan/CMakeLists.txt`,
  `test/CMakeLists.txt` (one `add_subdirectory(half_settle_plan)` line in alphabetical position)

**Interfaces:**
- Produces: `constexpr uint8_t halfSettlePasses(bool isHalf, bool firstSinceBegin, uint8_t requested)` in namespace
  `HalfSettlePlan`.
- Produces: `void GfxRenderer::requestPanelSync() const`. On the X3 the next `displayBuffer`/`refreshDisplay` runs the
  full sync with one `_normal` pass; elsewhere it does nothing.

- [ ] **Step 1: Write the failing test**

`test/half_settle_plan/HalfSettlePlanTest.cpp`:
```cpp
#include <gtest/gtest.h>
#include "HalfSettlePlan.h"
using HalfSettlePlan::halfSettlePasses;
TEST(HalfSettlePlan, PlainHalfArmsNothing) { EXPECT_EQ(halfSettlePasses(true, false, 0), 0); }
TEST(HalfSettlePlan, HalfAfterBeginKeepsOnePass) { EXPECT_EQ(halfSettlePasses(true, true, 0), 1); }
TEST(HalfSettlePlan, FastAfterBeginArmsNothing) { EXPECT_EQ(halfSettlePasses(false, true, 0), 0); }
TEST(HalfSettlePlan, RequestedSyncOnAnyMode) {
  EXPECT_EQ(halfSettlePasses(true, false, 1), 1);
  EXPECT_EQ(halfSettlePasses(false, false, 1), 1);
}
TEST(HalfSettlePlan, LargerRequestWins) { EXPECT_EQ(halfSettlePasses(true, true, 2), 2); }
```
`CMakeLists.txt`: copy `test/idle_gate/CMakeLists.txt`, with target `HalfSettlePlanTest` and include dir
`${REPO_ROOT}/lib/hal`.

- [ ] **Step 2: Run it to see it fail**

Run:
```
cmake -S test -B build/test -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/test --target HalfSettlePlanTest
```
Expected: compile error, `HalfSettlePlan.h: No such file`.

- [ ] **Step 3: Implement `HalfSettlePlan::halfSettlePasses` in `lib/hal/HalfSettlePlan.h`**

- The result is `max(requested, (isHalf && firstSinceBegin) ? 1 : 0)`.
- Header comment: the X3 full sync costs about 2.2 s against `_half`'s 433-462 ms, and the user's Refresh test on
  2026-12-01 showed the plain `_half` clears FAST residue. Cite the spec.
- No includes beyond `<cstdint>`.

- [ ] **Step 4: Run the test and see it pass**

Run: `cmake --build build/test --target HalfSettlePlanTest && ctest --test-dir build/test -R HalfSettlePlan --output-on-failure`
Expected: `100% tests passed`.

- [ ] **Step 5: Wire it into `HalDisplay`**

- `begin()`: record `panelSeqAtBegin_ = panelSeq.load(std::memory_order_relaxed)`. `panelSeq` is the file-static
  counter `nextPanelSeq()` bumps after every refresh, so move its definition above `armSettleFor`. Keep the existing
  `einkDisplay.requestResync()`; PR 5 removes it.
- `armSettleFor(mode)`:
  - Do nothing unless `HalCapabilities::panelNeedsHalfRefreshSettle()`.
  - Compute `passes = halfSettlePasses(mode == HALF_REFRESH, panelSeq.load() == panelSeqAtBegin_, pendingX3SettlePasses)`.
  - If `passes > 0`: `einkDisplay.finishDisplayAsync(); einkDisplay.requestResync(passes);`.
  - Then `pendingX3SettlePasses = 0`.
  - Rewrite the comment: a HALF is the plain `_half`, and the settle comes only on request or at the first refresh
    since `begin()`. Keep the 2026-11-17 async-finish reason.
- `requestResync(uint8_t)` keeps its body. Update its header comment: it is the sync request that
  `GfxRenderer::requestPanelSync()` sends, consumed by the next `displayBuffer`/`refreshDisplay`.
- `GfxRenderer::requestPanelSync() const { display.requestResync(1); }`, with a one-line comment naming the callers:
  sleep screens and Screen Repair.

- [ ] **Step 6: Build the C3 env**

Run: `~/.platformio/penv/Scripts/pio run -e default` (Windows: the penv path, see the `dev-tool-locations` memory).
Expected: `SUCCESS`. Note the `RAM:` and `Flash:` lines for the PR text.

- [ ] **Step 7: Commit**

```bash
git add lib/hal/HalfSettlePlan.h lib/hal/HalDisplay.h lib/hal/HalDisplay.cpp lib/GfxRenderer/GfxRenderer.h test/half_settle_plan test/CMakeLists.txt
git commit -m "fix(hal): the x3's half refresh is the plain _half unless a sync is asked for"
```

### Task 2: Sleep screens and Screen Repair ask for the sync

**Files:**
- Modify: `src/activities/boot_sleep/SleepActivity.cpp`: before each `renderer.displayBuffer(HalDisplay::HALF_REFRESH)`
  at ~192, ~778, ~1130, ~1302 and ~1464, and at ~1312 when its mode is HALF. Not `triggerDisplayAsync` at ~190,
  which gets a plain `_half` today.
- Modify: `src/activities/settings/ScreenRepairActivity.cpp` ~58, the HALF only. The FULL at ~103 never armed a
  settle.

**Interfaces:**
- Consumes: `GfxRenderer::requestPanelSync()` (Task 1).

- [ ] **Step 1: Add `renderer.requestPanelSync();` on the line before each listed `displayBuffer(HALF)`.**
  - At ~1312, call it only when that call's mode is HALF.
  - Every call must be followed directly by `displayBuffer`; nothing may ship in between.
  - One shared comment at `shipSleepGrayBase`: a sleep screen stays up for hours and keeps the X3's full sync (spec
    6.4).
- [ ] **Step 2: Check no request is left without its `displayBuffer`**

Run: `grep -n -A3 "requestPanelSync" src -r`
Expected: each hit is followed by `displayBuffer(` within the next three lines.
- [ ] **Step 3: Build and run the host suite**

Run: `pio run -e default`, then the full host suite per CLAUDE.md.
Expected: `SUCCESS`, then `100% tests passed`.
- [ ] **Step 4: Commit**

```bash
git commit -am "fix(sleep): sleep screens and screen repair keep the x3's full sync"
```

### Task 3: X3 device check and the PR

**Files:**
- Modify: `docs/secondary-buffer-management.md`. Its mention of the X3 HALF settle becomes: only on request and at
  the first refresh after `begin()`.

- [ ] **Step 1: Claim the X3.** Run `ListAgents`, tell the other sessions, and wait until no one holds COM6 (the
  `shared-device-other-sessions` memory).
- [ ] **Step 2: Record the baseline.** Run the checks in step 4 on the master CI build already in app1.
- [ ] **Step 3: Flash the PR build.** Use the `default` dev env, into app1 + otadata only; app0 stays untouched.
  Copy `web-<hash>.bin` to the card root (the `flash-copies-web-bundle` memory).
- [ ] **Step 4: Run the checks with `tools/devctl.py --port COM6 --log <file>`.** Each is a `Wait complete: X3_DRF_*`
  line:

| Case | Master | Expected on the PR |
|---|---|---|
| Settings entry once 4 FASTs have passed (Home <-> Settings 3x) | `X3_DRF_full` ~2188 ms | `X3_DRF_half` 430-470 ms |
| Reader exit to Home | `X3_DRF_full` | `X3_DRF_half` |
| EPUB cadence page (turn 15 pages, pre-rendered) | `X3_DRF_full` | `X3_DRF_half` |
| Sleep (power button), light and Dark Mode | `X3_DRF_full` + `_normal` pass | unchanged |
| Wake from sleep into the book | `X3_DRF_full` + one pass | unchanged |
| TXT first open after the Indexing popup | `X3_DRF_full` | `X3_DRF_half`; photograph the page for the user |

- [ ] **Step 5: Restore the X3 as found.** Put master's CI build back in app1, put the book back at its page, and
  tell the other sessions it is free.
- [ ] **Step 6: Before the PR,** run the full host suite on the final tree (`100% tests passed`), `pio run -e default`
  and `pio run -e gh_release`. CI builds the S3 envs.
- [ ] **Step 7: Commit the doc, push `fix/x3-half-clean`, open the PR.**
  - The body:
    - the device table;
    - the photo, if the user is satisfied with it;
    - RAM and Flash compared with master;
    - a note that the spec and both plans ride along.
  - Then run `gh pr checks`.
