# Left / Right Switch Tabs on Four-Key Boards Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** On boards with Left, Right, Up and Down keys, a short Left/Right on a tabbed list switches to the previous / next tab.

**Architecture:** One new flag on `ListDeclaration` and `ListGrammar::Shape`; the grammar turns a short Left/Right into `TabPrev`/`TabNext` and labels the front boxes `Tab`; the controller asks its host for the neighbouring tab's name. `TabbedUiListActivity` sets the flag from `HalCapabilities::hasFourDirectionKeys()`.

**Tech Stack:** C++20 firmware, host GoogleTest (`test/list_grammar`).

**Spec:** `docs/superpowers/specs/2026-12-18-tabs-on-left-right-design.md` (folded into `docs/design/list-input-harmonization.md`, R4 and R8, by Task 3; in git history)

## Global Constraints

- Only boards where `HalCapabilities::hasFourDirectionKeys()` is true change; every other board keeps the default stepping pair.
- Long Left/Right keep paging (with hold-repeat); long Up/Down keep switching tabs.
- A declared Left/Right pair still replaces the default pair.
- No new i18n strings: the hints reuse each screen's `tabLabel()`.
- No board `#ifdef` and no board-name check in feature code.

## Review Focus

- Landscape on the X3/X4: logical Left/Right are the physical side keys; the tab switch and its hint follow the logical direction (`keyFor()`, `mapHints()`), nothing else to do, check on the device.
- A double press of Left/Right moves two tabs; on a two-tab list that lands on the same tab without harm (`switchTab()` wraps).
- A non-tabbed list with the flag set still steps: the flag acts only together with `tabbed`.
- A held Left/Right still pages and repeats; a short press after it switches tabs and stops nothing else.
- A declared pair on a tabbed list with the flag wins over the tab switch.

---

### Task 1: The grammar rule and its labels

**Files:**
- Modify: `src/util/ListGrammar.h` (`Shape`, `FrontLabel`)
- Modify: `src/util/ListGrammar.cpp` (`shortSide()`, `labelsFor()`)
- Test: `test/list_grammar/ListGrammarTest.cpp`

**Interfaces:**
- Produces: `bool ListGrammar::Shape::leftRightSwitchTabs` (default false); `ListGrammar::FrontLabel::Tab`.
  With `tabbed && leftRightSwitchTabs` and neither side declared: short Left → `{TabPrev, 1}`, short Right →
  `{TabNext, 1}`, Double → same command with `times` 2; `labelsFor()` → `{Tab, Tab}`.

- [ ] **Step 1: Write the failing tests.** Extend the `shape()` helper with a fifth parameter `leftRightSwitchTabs`. Add:
  - `ListGrammarCommand.LeftRightSwitchTabsWithFourKeys`: Short Left → TabPrev ×1, Short Right → TabNext ×1, Double Left → TabPrev ×2, Double Right → TabNext ×2.
  - `ListGrammarCommand.LeftRightLongStillPagesWithFourKeys`: Long Left → PagePrev, Long Right → PageNext; Long Up/Down → TabPrev/TabNext.
  - `ListGrammarCommand.TabSwitchNeedsATabbedList`: flag set, `tabbed` false → Short Left/Right step (StepPrev/StepNext ×1).
  - `ListGrammarCommand.DeclaredPairWinsOverTabSwitch`: tabbed + flag + right declared and available → Short Right = RightAction, Short Left = None.
  - `ListGrammarLabels.TabSwitchShowsTheTab`: tabbed + flag → `{Tab, Tab}`; flag without `tabbed` → `{Step, Step}`.
  - Extend `ListGrammarLabels.LabelsAgreeWithCommands` so a `Tab` label goes with a TabPrev/TabNext command.
- [ ] **Step 2: Run** `cmake --build build/test --target ListGrammarTest && ctest --test-dir build/test -R ListGrammar` (Bash). Expected: compile failure on the missing member.
- [ ] **Step 3: Implement** the flag, the enum value, the rule in `shortSide()` (before the declared-pair branch, guarded by no side declared) and the `labelsFor()` case. Comment the flag: why (#1174) and that it acts only with `tabbed`.
- [ ] **Step 4: Run** the same command. Expected: all ListGrammar tests pass.
- [ ] **Step 5: Commit** `feat(lists): short left/right switch tabs where the grammar is told to`.

### Task 2: Wire it to the tabbed screens

**Files:**
- Modify: `src/activities/ListController.h` (`ListDeclaration`, `ListHost`)
- Modify: `src/activities/ListController.cpp` (`shape()`, `apply()`, `composeFront()`, `drawHints()`)
- Modify: `src/activities/UiListActivity.h` (`ControllerHost`, a new virtual beside `switchTab`)
- Modify: `src/activities/TabbedUiListActivity.h/.cpp` (`tabbedDeclaration()`, the override)

**Interfaces:**
- Consumes: Task 1's `Shape::leftRightSwitchTabs`, `FrontLabel::Tab`.
- Produces: `bool ListDeclaration::leftRightSwitchTabs`; `virtual const char* ListHost::listTabLabel(int direction) const` (default `nullptr`); `virtual const char* UiListActivity::neighbourTabLabel(int direction) const` (default `nullptr`), overridden in `TabbedUiListActivity` to return `tabLabel()` of the wrapped slot `direction` away, `nullptr` when `tabCount() <= 0`.

- [ ] **Step 1:** `ListController::shape()` copies the flag. `apply()` passes `±result.times` to `host.onListTab()` (long Up/Down keep times 1).
- [ ] **Step 2:** Hints: resolve each front box's text from its `FrontLabel` (`Tab` → `host.listTabLabel(-1 / +1)`); a null or empty text shows the glyph alone. Keep the glyph first.
- [ ] **Step 3:** `tabbedDeclaration()` sets `leftRightSwitchTabs = HalCapabilities::hasFourDirectionKeys()`. Update the class comment in `TabbedUiListActivity.h` (the Left/Right line).
- [ ] **Step 4: Build** `pio run -e default` (C3 lock `C:/tmp/pio-c3.lock`, core dir `C:\pc3`). Expected: SUCCESS; note the RAM/Flash lines against a master build.
- [ ] **Step 5: Host suite**: full build and ctest (Bash). Expected: only the known Windows-only failures.
- [ ] **Step 6: Device (X4):** Settings → Right/Left cycle Display ↔ Reader ↔ Controls ↔ System and wrap; hints read `« <prev>` / `» <next>`; a held Right pages; Up/Down step; long Up/Down switch tabs; same in the reader menu; landscape: the side keys switch tabs.
- [ ] **Step 7: Commit** `feat(settings): left/right switch tabs on boards with four direction keys`.

### Task 3: Docs

**Files:**
- Modify: `docs/design/list-input-harmonization.md` (R4, R8, the `Shape` listing, the per-screen table)
- Modify: `docs/user-guide/getting-started.md` ("Moving Through Lists"), `docs/user-guide/settings.md` (tab bar paragraph), `docs/user-guide/reading.md` (Reader Menu paragraph)
- Delete: `docs/superpowers/specs/2026-12-18-tabs-on-left-right-design.md` (its lasting part is in the design record; the plan stays)

- [ ] **Step 1:** Write the rule and the boards it applies to (X3, X4, X4 Classic) in each file.
- [ ] **Step 2: Commit** `docs(lists): left/right switch tabs on four-key boards`.
