# Display datasheet review: follow-ups (implementation plan)

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Act on the 2026-12-03 review of the panel drivers against their datasheets:
- keep every panel bus within a clock the chip is known to take;
- correct the comments and docs the review found wrong;
- land the speed and power gains the sheets support, each only after a run on its board;
- file every remaining device experiment as a future_work item.

**Architecture:**
- Nearly all code is in the FreeInk SDK (`jpirnay/freeink-sdk`, branch `witchhunt`). Each SDK PR is followed by a
  firmware PR that bumps the `freeink-sdk` pin.
- The firmware itself changes in only three places:
  - the idle power-off gate in `HalCapabilities`;
  - a shared formatter for the panel-probe bytes;
  - docs.
- Phase 1 (Tasks 1-5) is compliance, diagnostics and docs. Host tests and a smoke boot gate it.
- Phase 2 (Tasks 6-11) is one gain per task. Each is gated by a named run on a named board. A task whose run fails is
  not merged; its result goes into its future_work item.

**Tech stack:**
- SDK: C++17 drivers with host tests run by Python runners (`docs/testing.md` in the SDK).
- Firmware: C++20 (PlatformIO, ESP32-C3/S3), GoogleTest under CMake.
- Device runs: the serial test API and `tools/devctl.py`.

**Spec:**
- `docs/superpowers/specs/2026-12-03-display-datasheet-review-uc8179.md`: finding IDs F1-F10.
- `docs/superpowers/specs/2026-12-03-display-datasheet-review-x3-murphy.md`: X-1 to X-8, M-1 to M-3.
- `docs/superpowers/specs/2026-12-03-display-datasheet-review-solomon.md`: S1677-01 to -07, S2677-01 to -05,
  DOC-01 to -04.
- `docs/superpowers/specs/2026-12-03-display-datasheet-review-upstream-commits.md`: Free-Ink's recent driver commits
  against the sheets, and CrossPoint #4608. Added during execution; it corrects F2 (Task 6) and adds the drift check
  (Task 8).
- `docs/vendor/README.md`: the datasheets, and the evidence that the X3's chip is a UC8179c.

Line numbers below are at SDK `aa0074c6` and firmware `c4ab1c65a`. If `witchhunt` or `master` has moved, find the
code by the quoted text.

## Working setup

- **SDK task:**
  - Worktree off `origin/witchhunt` of `jpirnay/freeink-sdk` (`C:/tmp/wt-sdk-<task>`).
  - Open the PR into `witchhunt`.
  - Run host tests from the SDK root, as the SDK's `docs/testing.md` says (`python3 <runner>`).
- **Firmware task:**
  - Worktree off `origin/master`. Run `git submodule update --init freeink-sdk`, then check out the SDK commit
    under test inside `freeink-sdk/`.
- **Device runs:** use a firmware build whose submodule sits on the SDK branch under test, before the SDK PR merges.
- **The pin bump:** comes after the SDK PR is on `witchhunt`. It pins `witchhunt`'s tip (CI job `sdk-pin`).
- **Builds:** run `pio run -e default` and `pio run -e gh_release` locally. The S3 envs are left to CI.
- **Before every firmware PR:** run the whole host suite (`cmake --build build/test && ctest --test-dir build/test
  --output-on-failure -j4`) and read "100% tests passed".

## Global Constraints

- **SDK change policy** (`docs/display-driver-references.md` in the SDK), verbatim:
  - "Controller-only matches are evidence for command semantics, RAM lifecycle, and optional registers—not for
    analog values, gate geometry, or LUT timing."
  - "Waveforms and forced-temperature values are panel-specific. Never copy them solely because the controller
    name matches."
- SDK commits land on `witchhunt` before a firmware pin reaches `master`.
- No board-name `#ifdef` or board check in firmware feature code. Board knowledge lives in `HalCapabilities`.
- **Devices:**
  - The X3 takes test builds in app1 only, and gets the latest master back in app1 afterwards.
  - The Picco on COM9 runs Onyx's partition table. Upload the app at `0xE0000` plus otadata. Never run
    `pio run -e picco -t upload`.
  - Murphy (COM10) and T5S3 (COM7) test builds go to app1. Ports move, so check them first.
  - Message every live peer session before taking a device.
- Quote times from the serial log's wait lines (`8179_DRF`, `X3_DRF_*`, `refresh`, `SSD2677 power off`). Quote size
  from the `RAM:` and `Flash:` lines against a master build.
- **Not to do** (spec, "Not worth using" and X-4):
  - calendula-os #215 / PR #92's CDI change, which sets DDX=11;
  - windowed refresh or partial scan;
  - Dual SPI;
  - LUT caching;
  - AUTO (0x17) for page turns;
  - dropping the X3's init fill (`Uc8253X3Driver.cpp:175-178`), which `skipInitialResync()` relies on.
- Commit subjects are `type(scope): summary`, lowercase. No AI trailers. One concern per commit.
- Every PR body says what ran on which device and what did not.

## Decisions this plan takes (overrule at review)

- **D1. No UltraChip SPI cap (revised 2026-12-03, during execution; the draft capped at 20 MHz).**
  - The UC8179c sheet says "up to 20MHz" (p. 3), while its write timing asks for a 100 ns cycle, 10 MHz
    (p. 59).
  - X3 units (UC8179c) in the field have run at 40 MHz for months, and the user measured it 50-100 ms faster
    per refresh than 20 MHz. Neither sheet figure is a hard limit, so the board profile keeps deciding, and
    Task 1 corrects only the comments.
  - Whether 40 MHz becomes the X3 default is the user's decision, made on a 20 vs 40 MHz measurement (Task 3's
    device run, `spi-clock.md`).
  - Bench result, 2026-12-03: one X3 at 40 MHz never saw BUSY end, so most likely no refresh ran
    (`spi-clock.md`, "Measured on the X3"). D1 stands only because Phase 1 changes no clock; the user is to
    reconfirm it with that result in view before any task raises or keeps a clock above 20 MHz on an UltraChip
    part.
  - **Decided 2026-12-04: D1 is reversed; the cap stands at 20 MHz.** The user asked for a 20 against 40 MHz
    measurement on the X3 and the sheet's value if the difference was negligible. The A/B repeated the bench result
    (no refresh at 40 MHz) and showed a working 40 MHz could save about 21 ms of a 652 ms page turn. The SDK adds
    `UltraChipSpi.h` as Task 1's draft had it, except that a profile of 0 keeps today's 16 MHz default (no UltraChip
    profile uses 0).
- **D2. The C3 X4's SSD1677 keeps 40 MHz.** Only its comment changes. The read-back experiment in E-SPI decides
  further.
- **D3. Idle power-off on the X4, X4 Pro and X4 Classic starts at the X3's 120 s.**

## Review Focus

1. **A chip that misreads bytes at the new clock**, cold or at low battery, showing stray pixels or a dropped LUT
   byte. Task 1's device step checks this at room temperature. Cold and low-battery runs are in E-SPI.
2. **The first page turn after an idle power-off on an X4-family board.** It must stay FAST and look the same as
   any other turn, not a HALF and not faded. Pinned by Task 8's host tests and its device step.
3. **The N2OCP copy under three conditions:** after a refresh that powered off (`turnOff`), after a HALF, and inside
   the whole-panel PTIN window. The following FAST must not show the page before last. Pinned by Task 6's device
   step, and its host test keeps the FULL and HALF seed uploads.
4. **Deep sleep, or the next refresh, right after a power-off that was not waited for (Picco).** No command may go
   out while BUSY_N is low. Pinned by Task 9's host test.
5. **The UC8279d X3 after the 7-byte REV read.** Its promotion still decides on byte 2 and gives the same verdict.
   Pinned by Task 3's host test.

---

## Phase 1: compliance, diagnostics, docs

### Task 1: cap the UltraChip SPI clock (F1, X-1)

> **Executed in two steps.** First as comments only (D1, revised): the driver and `BoardConfig.h` comments stated
> p. 3, p. 59 and the field evidence, and `test_pro.cpp` was ported to the current gray16 image API, because
> `run_pro.py` no longer compiled on `witchhunt`. Then, after the X3 A/B of 2026-12-04 (D1, "Decided"), as drafted
> below: `UltraChipSpi.h`, the four `spiHz()` functions and `testUltraChipSpiCap()`, except that a profile of 0
> keeps 16 MHz.

**Files:**
- Create: `libs/display/FreeInkDisplay/src/driver/UltraChipSpi.h` (SDK).
- Modify (SDK):
  - `Uc8179Driver.cpp:139-142`;
  - `Uc8279X4Driver.cpp:249-252`;
  - `Uc8279Driver.cpp:36-39`;
  - `Uc8253X3Driver.cpp:78-81`;
  - `libs/hardware/BoardConfig/include/BoardConfig.h:1183-1196` (comment only).
- Modify: the runners that copy driver files by name, when a copied driver now includes the new header:
  `test/host/run_uc8253_power.py:15`, `run_uc8279.py`.
- Test: `libs/display/FreeInkDisplay/test/host/test_pro.cpp`.

**Interfaces:**
- Produces, in namespace `freeink`:
  - `constexpr uint32_t kUltraChipSpiCapHz = 20000000u;`
  - `constexpr uint32_t kUltraChipSpiDefaultHz = 10000000u;`
  - `inline uint32_t ultraChipSpiHz(uint32_t profileHz)`: returns `kUltraChipSpiDefaultHz` when `profileHz` is 0,
    else `min(profileHz, kUltraChipSpiCapHz)`.
  - The header comment cites UC8179c p. 3 and p. 59 and D1.
- The UC8253c Murphy driver (4 MHz, in spec) and the SSD1677 driver are untouched.

- [ ] **Step 1: write the failing test.** Add `testUltraChipSpiCap()` to `test_pro.cpp` and call it from `main`.
  - For `BoardConfig::ACTIVE.displaySpiHz` = `40000000`, `20000000`, `10000000` and `0`, assert `Uc8179Driver().spiHz()`
    and `Uc8279X4Driver().spiHz()` are `20000000`, `20000000`, `10000000` and `10000000`.
  - Assert `Ssd1677Driver().spiHz() == 40000000` at `40000000` (D2).
  - Restore the stub's value at the end.
- [ ] **Step 2: run it and see it fail.** Run `python3 libs/display/FreeInkDisplay/test/host/run_pro.py`.
  - Expected: an assertion failure in `testUltraChipSpiCap`. Today the drivers return 40 MHz, and 16 MHz for 0.
- [ ] **Step 3: implement.** Add the header. The four `spiHz()` functions return
  `ultraChipSpiHz(BoardConfig::ACTIVE.displaySpiHz)`. Fix the comments:
  - "rated to 20 MHz" becomes the p. 3/p. 59 statement.
  - "X3 (UC8253) runs the SPI bus at 16 MHz" goes.
  - In `BoardConfig.h:1188-1191`, "the UC8253 datasheet maximum" becomes "the UC8179c's stated 20 MHz (p. 3); its
    write timing table allows 10 MHz (p. 59)".
- [ ] **Step 4: run the runners and see them pass.** Run `run_pro.py`, `run_uc8253_power.py`, `run_uc8279.py`,
  `run_uc8279c_a4.py` and `run_picco.py`. Expected: each exits 0.
- [ ] **Step 5: commit.** `fix(display): cap ultrachip spi at the chip's stated clock`.
- [ ] **Step 6: device smoke.**
  - **X3 (app1):** boot. The panel paints, and 20 page turns in a text book and one image page look clean. The clock
    is unchanged at 20 MHz, so this is a no-regression check.
  - **C3 X4 with an UltraChip part,** if one is at hand (boot log `promoted SSD1677 -> UC8179` or `-> UC8279`):
    show a 1-pixel checkerboard and 20 text pages. Compare with a master build.
  - If no such unit is at hand, say so in the PR.

### Task 2: SDK comment corrections (F6, X-5, DOC-04, S1677-07)

Comments only. Each correction states what the sheet says, with its page.

**Files (SDK, all under `libs/display/FreeInkDisplay/src/driver/` unless stated):**
- `Uc8179Driver.cpp:59-62`, `:118-121`; `Uc8179Driver.h:52`: CCSET `0x02` is TSFIX (p. 38). TSSET is a forced
  temperature, `0x1E` = 30 °C and `0x5A` = 90 °C, not a "frame-rate lever" (p. 39, p. 48).
- `Uc8179Driver.cpp:60`, `:179`, and `CMD_LV_SELECTION` in `Uc8253X3Driver.cpp`: `0xE1` is undocumented in the
  UC8179c (p. 11). Stock firmware sends it, so it stays.
- `Uc8179Driver.h:44-45`, `Uc8179Driver.cpp:114`: PSR has one data byte. The second is ignored (p. 40).
- `Uc8179Driver.cpp:471-476`: PFS is only the source-to-gate power-off interval (p. 15). It does not shorten a
  waveform.
- `Uc8179Driver.h:24-26`: init programs the booster. PLL and VCOM_DC stay at their power-on or OTP values.
- `Uc8253X3Driver.cpp:364-368`: the X3's CDI is the UC8179c's, where bit 3 is N2OCP (p. 27). Our chip is a UC8179c.
  "No N2OCP bit" holds only for the UC8253c.
- `libs/hardware/XteinkDetect/src/XteinkDetect.cpp`:
  - `:42` and `:93-106`: the VER layout is PROD_REV[23:0], LUT_REV[23:0], then CHIP_REV, fixed at `0x0C` on the
    UC8179c (p. 32). The UC8253c returns a fixed `0x09` in byte 2 (UC8253c p. 34).
  - Around `:291` and `:309`: the UC8253c does define ROTP `0xA2` (UC8253c p. 38). An `FF` read means blank OTP.
- `Ssd1677Driver.h:26` and the config comment beside `0x5A`: `0x1A = 0x5A` forces 90 °C (SSD1677 p. 26, p. 18).
- `Ssd1677Driver.cpp:57`: SM=0 is the interlaced one (p. 36).
- `Ssd1677Driver.cpp:1438`: the sheet has one deep sleep mode. The Picco's `0x01` is undefined (p. 24).
- `Ssd1677Driver.cpp:43-44`: the sheet contradicts itself on the names of `0x46`/`0x47` (p. 34-35 vs p. 41).
- `Ssd2677Driver.cpp:59-66`, `:172-174`: the "OTP waveform codes" are forced temperatures (SSD2677 p. 26). `0x19` is
  25 °C; `08/0F/19/23` are 8/15/25/35 °C; `E8/EB/EE/F1` are −24/−21/−18/−15 °C; `0xFA` is −6 °C.
- `Uc8279cA4Driver.cpp:55`: `EpdBus::reset()` now holds 10 ms low, not 2 ms.
- `Uc8179Driver.cpp:211-216` (`configureDirectGrayscale()`, F8): PWR bytes 1 and 2 are swapped against the sheet
  (p. 13) and against the 16-level pass (`Uc8179Gray16Luts.h:48`). Say so. No firmware path reaches
  `GrayscaleMode::Direct`, so the bytes stay.

- [ ] **Step 1: edit the comments.** One commit for the UltraChip files, one for the Solomon files.
- [ ] **Step 2: check that only comments changed.**
  - Run `git diff witchhunt -U0 -- '*.cpp' '*.h' | grep '^[+-]' | grep -v '^[+-][+-]'`. Every line must be a comment
    or blank.
  - Run every runner from Task 1, Step 4. Each exits 0.
- [ ] **Step 3: commit.** `docs(display): correct ultrachip register comments against the uc8179c sheet`, then
  `docs(display): correct solomon comments against their sheets`.

### Task 3: read seven REV bytes, and show them (X3 identity)

The X3's chip is a UC8179c if REV byte 7 is `0x0C` (`docs/vendor/README.md`, X3 section). The probe reads 3 bytes on
the X3 and 5 on the X4 family; at its ~500 kHz bit-bang, 4 more bytes add about 64 µs.

**Files:**
- Modify (SDK):
  - `libs/hardware/XteinkDetect/include/XteinkDetect.h:80-97`: `uint8_t ver[7]`, and the `verBytesRead` comment.
  - `libs/hardware/XteinkDetect/src/XteinkDetect.cpp`: the X3 read (`:185`) and the X4 read (`:280`).
- Test (SDK): `libs/hardware/XteinkDetect/test/host/test_display_probe.cpp`, run as its `README.md` says.
- Create (firmware): `src/util/PanelProbeText.h`; `test/panel_probe_text/PanelProbeTextTest.cpp` and
  `CMakeLists.txt`, following `test/idle_gate/`.
- Modify (firmware): `src/activities/settings/BootDiagnosticsActivity.cpp:151-154` and
  `src/network/CrossPointWebServer.cpp:1272-1275`. These two copies now share the formatter.

**Interfaces:**
- SDK: both probe paths read seven VER bytes into `g_probeDiag.ver` and set `verBytesRead = 7`. Every comparison and
  verdict keeps the bytes it uses today: X3 bytes 0-2; X4 bytes 0-4, both passes. `detectX3DisplayController()` and
  `detectXteinkDisplayController()` keep their 5-byte parameters.
- Firmware: `inline size_t formatPanelProbe(char* out, size_t outSize, const uint8_t* ver, uint8_t verCount,
  uint8_t flg, uint8_t verdict, bool mtp)`.
  - Writes `ver` and `verCount` bytes (clamped to 7) as ` %02X`, then ` flg %02X v%u`, then ` mtp` when set.
  - Always NUL-terminates, and returns the length written.

- [ ] **Step 1: write the failing SDK test.**
  - Extend every `0x70` reply in `test_display_probe.cpp` to seven bytes; the X3 case is `00 00 01 FF FF FF 0C`.
  - Assert `diag.verBytesRead == 7 && diag.ver[6] == 0x0C`.
  - The sampled-bit count for the X3 read becomes `56` (it was `24`).
  - A UC8279d reply (byte 2 = `0x66`) still gives `X3DisplayVerdict::Uc8279Confirmed` (Review Focus 5).
- [ ] **Step 2: run it and see it fail.** Expected: `verBytesRead == 3` and `== 5` assertion failures.
- [ ] **Step 3: implement the SDK change.**
- [ ] **Step 4: run it and see it pass.** Also run `run_pro.py`, which compiles the controller selector.
- [ ] **Step 5: commit (SDK).** `feat(detect): read the controller's full revision`.
- [ ] **Step 6: write the failing firmware test.**
  - `PanelProbeText.SevenVerBytesShowChipRevision`: `{00,00,01,FF,FF,FF,0C}`, flg `0x13`, verdict 2, mtp true →
    `"ver 00 00 01 FF FF FF 0C flg 13 v2 mtp"`.
  - `PanelProbeText.ThreeVerBytesPrintThree`: `{66,00,00}`, `0x00`, 1, false → `"ver 66 00 00 flg 00 v1"`.
  - `PanelProbeText.TruncatesWithinTheBuffer`: `outSize` 10 → `strlen(out) == 9`.
- [ ] **Step 7: run it and see it fail, then implement, then see it pass.** Both call sites use the formatter with
  `probe.verBytesRead`.
- [ ] **Step 8: commit (firmware).** `feat(diag): show every panel revision byte the probe read`.
- [ ] **Step 9: device run.**
  - Boot the X3 (app1) and open Settings > System > Boot Diagnostics. Record the `ver` row.
  - If a UC8279d X3 or an X4 Pro is at hand, record theirs: the X4 Pro's UC8179 is the control for the expected
    `0C`.
  - Update `docs/vendor/README.md`'s X3 section with the bytes read, the unit and the date:
    - `0C` confirms the UC8179c.
    - Anything else reopens the question. Say so there, and do not claim the UC8179c.

### Task 4: firmware pin bump and doc corrections (PR F1)

**Files:**
- Modify: `platformio.ini:416-420`, the overclock comment. Replace it with:
  - the flag takes the C3 X4 profile from 10 to 40 MHz: twice the SSD1677's 20 MHz write maximum (P 6/47);
  - UltraChip units the probe finds on a C3 X4 keep the profile's clock; the UC8179c sheet states 20 MHz
    (p. 3) and a 100 ns write cycle (p. 59), and X3 units in the field run 40 MHz (D1);
  - the X3 has its own 20 MHz constant and ignores the flag;
  - the evidence question is in future_work (Task 5's `spi-clock.md`).
- Modify `docs/contributing/eink-controllers.md`:
  - `:71-75`: DTM1 holds the shown frame after a refresh only with CDI N2OCP=1 (UC8179c p. 27, off by default). The
    X3 and UC8179 drivers set it (`0x29`/`0xA9`); the UC8253c has no such bit.
  - `:78`: the UC8179 init programs the booster; PLL and VCOM_DC are not written.
  - Add one line: the UltraChip TSSET and the SSD1677 `0x1A` values are forced temperatures. (As executed: the
    SSD1677 otherwise loads its internal sensor, `0x18 = 0x80`, so the line says no driver reports the
    temperature to the firmware, not that none is read.)
- Modify: the `freeink-sdk` pin, to `witchhunt`'s tip containing Tasks 1-3.
- Add: this plan and its three spec files, already on this branch.

- [ ] **Step 1: build.** Run `pio run -e default` and `pio run -e gh_release`. Record `RAM:` and `Flash:` against
  master. Expected: within a few hundred bytes.
- [ ] **Step 2: run the host suite.** Read "100% tests passed".
- [ ] **Step 3: commit.** `chore(sdk): pin the datasheet comment fixes and revision read` and
  `docs: correct the controller notes against the datasheets`.
- [ ] **Step 4: open PR F1.** It carries Tasks 1-4. Run `gh pr checks` after the push.

### Task 5: future_work items for the experiments (docs PR)

**Files:**
- Create `docs/future_work/panel-controllers.md`, the topic page. It says what the topic is, links the spec files,
  and holds the "Not to do" list from the Global Constraints with each reason, plus F10's warning: the UC8279
  one-pass path's `0x11` after each plane must not be copied into the UC8179 driver (p. 17: it can start a refresh).
- Add a row for it in `docs/future_work/README.md`.
- Create `docs/future_work/panel-controllers/`, one file per item. Each file has the finding IDs, what is open, why
  it matters, where in the code, the device test copied from the spec, the gate that would make it a change, and
  the expected gain with its source.

| File | Findings |
|---|---|
| `spi-clock.md` | X-1 and F1 follow-up: X3 at 20 vs 40 MHz (units in the field run 40; the user decides the default) and 10 MHz, cold and at low battery. S1677-03: C3 X4 SSD1677 RAM read-back at 40 MHz; X4 Pro and X4C SSD1677 at 20 MHz (−38 ms/turn); upstream's reason for 10 MHz on the X4 Pro |
| `ssd1677-fast-lut-reload.md` | S1677-02: FAST timing with `0xFC`/`0xDC`/`0xCC`/`0x1C`; the post-HALF 90 °C proof; why `FREEINK_X4_FAST_DU_SHORTCUT` ghosted |
| `ssd1677-ram-ping-pong.md` | S1677-04: read `0x2D` first; the three-FAST moving-block test |
| `ssd1677-small-items.md` | S1677-07: double auto-fill at boot, per-byte LUT transactions, `0x21 = 0x88` inversion, the HV-ready read |
| `uc8179-custom-lut-analog.md` | F3: VCOM_DC, voltages and PLL in REG=1 frames; the four-way lab run; F9's 200 Hz check and the border after `displayGray()` |
| `uc8179-otp-and-temperature.md` | F5: the `0xA2` dump, `0x40` reads warm and cold; the probe already captures 48 MTP bytes (`XteinkDisplayProbeDiag::mtp`) |
| `ultrachip-reset-timing.md` | F7 (UC8179 `reset(50)` at four sites): 1 ms low and a 2 ms settle over 100 wakes. F10: the A4's 130 ms reset on each return from gray |
| `uc8279-n2ocp.md` | F10: CDI `0x9F`/`0xDF` with Task 6's test, on the UC8279 X4 and the UC8279d X3; idle power-off for `Uc8279X4Driver` |
| `murphy-one-plane-fast.md` | M-2: the cold-A, warm-B, three-warm test |
| `murphy-reset-per-refresh.md` | M-1 step 2, after Task 10: drop the reset itself, watching for the half-latch |
| `ultrachip-frame-rate.md` | M-3: PLL 100-200 Hz for finer gray steps; the lab's Test 2 ladder |
| `x3-idle-power.md` | X-7: idle timer 120 s → 10-20 s from the `X3_PON` time, with a static-page drift check (Task 8); X-6: PWS `0xE3` with a current probe |
| `x3-fixed-overhead.md` | X-4's open part: 120-140 ms per refresh unexplained; needs a logic analyser on BUSY |
| `picco-gate-count.md` | S1677-05: FAST time with `01 8F 02` vs `DF 01 02` on a YRD or DEPG unit |
| `picco-deep-sleep-value.md` | S1677-06: the BUSY level after `deepSleep()`, or sleep current, at `0x01` vs `0x03` |
| `sticky-temperature.md` | S2677-02: read `0x40` at boot; pick stock's bucket. S2677-04: `E6`+`A5` without a reset |
| `picco-init-writes.md` | S2677-03: with LUT_EN=0 the Picco's `0x01` and `0x82` writes may be dead (the VSPL bench check); reserved BTST, CCSET and PTLW values. S2677-05: reset pulse 10 vs 20 ms, only if a failed wake is ever seen |
| `ultrachip-small-items.md` | F9: the 120 padding rows per plane (20 % of each upload), AUTO `0xA7` for the sleep screen, FLG/LPD reads, `waitBusy()` with no timeout. X-8: border drive and BDV=01 for Dark Mode. X3: DSP `0x11` and TRES 600 vs 528 (do not change TRES untested); FLG instead of `_isScreenOn` |

- [ ] **Step 1: write the files.**
- [ ] **Step 2: check the links.** Every relative link in the new files resolves: `grep -o '](\([^)]*\))'` each file
  and `ls` each target.
- [ ] **Step 3: commit and open the PR.** `docs(future-work): file the panel-controller experiments`.

---

## Phase 2: gains the sheets support, each gated by a board

Each task is one SDK PR plus one pin-bump PR. The tasks are independent, so any order works. A failed device gate
means: record the result in the matching future_work file, and close the branch.

### Task 6: UC8179 relies on N2OCP; drop the redundant DTM1 uploads (F2)

**Files:**
- Modify (SDK): `Uc8179Driver.cpp`:
  - `:523` (`displayFinish()`);
  - `:300` (`transitionGrayscaleBaseFinish()`);
  - `:929-930` (`finishTextFrame()`: both DTM1 and DTM2).
- Keep: the FULL white seed (`:444`), the HALF inverted seed (`:441`), and the two base restores after
  `displayGray()` (`:817-818`).
- Test: `test_pro.cpp`.

**Interfaces:** none new. `_oldPlaneValid` and `_bwPlanesSynced` are still set where the uploads were: the chip's
copy makes them true.

> **Correction (2026-12-03, `docs/superpowers/specs/2026-12-03-display-datasheet-review-upstream-commits.md`).** Keep `:929-930`. Under the default
> `RestTextAa`, DTM2 holds the rest/to-white code plane and `finish()` rewrites `high()`, the page's white plane:
> the two writes are not duplicates, and N2OCP would copy the code plane, not the page. For `finishTextFrame`,
> port upstream's deferred DTM1 restore instead (Free-Ink c0d0c5d5 + 260213d9): write DTM1 only, just before a
> FAST, and drop the DTM2 write; check `displayWindow` and XTF_PRE_BW_MID for reads of DTM2 outside the
> rewritten area. Step 1's expected counts for the text path change with it.

- [ ] **Step 1: write the failing test.** Add `testUc8179ReliesOnN2ocp()`:
  - After `begin` and a FULL, `bus.clear()`, then a FAST with `turnOff` false:
    - `writesOf(bus, 0x10) == 0` and `writesOf(bus, 0x13) == 1`;
    - a `0x50` write of `0x29` comes before the `0x12` write;
    - `lastRegister(bus, 0x50) == 0xA9`.
  - The same with `turnOff` true.
  - After a FULL from a fresh `begin`, exactly one `0x10` write of `0xFF` bytes (the seed). After a HALF, exactly
    one `0x10` write (the inverted seed).
- [ ] **Step 2: run it and see it fail.** Run `run_pro.py`. Expected: `writesOf(bus, 0x10) == 0` fails.
- [ ] **Step 3: remove the three uploads.** Replace the comment at `:520-522` with the N2OCP reason (p. 27). Existing
  assertions that count a post-refresh `0x10` upload now fail, in `testAsyncFrame`, `testOnePassFrame` and
  `testRestTextFrame`: set each to the new count, and keep every assertion about seeds.
- [ ] **Step 4: run every runner.** Each exits 0.
- [ ] **Step 5: commit.** `perf(uc8179): let n2ocp keep the old plane`.
- [ ] **Step 6: device gate.** Use an X4 Pro, or a C3 X4 whose boot log says `promoted SSD1677 -> UC8179`.
  - 30 page turns in a text book. No text of the page before last may show on any page. This is the A/B/C test of
    F2: if OLD kept A, B's ink stays on C.
  - Repeat with Sunlight Fading Fix on (POF after each refresh), after a HALF, and on 10 AA pages (two-pass and
    one-pass).
  - Record `8179_DRF` and key-to-ready times against master.
  - **If no UC8179 unit is at hand:** stop here and leave the SDK PR as a draft. Add
    `panel-controllers/uc8179-n2ocp.md`, naming the draft PR and this device run.

### Task 7: X3 drops uploads the chip already holds (X-3)

**Files:**
- Modify (SDK): `Uc8253X3Driver.cpp`:
  - `:471`: DTM1 after `X3_GRAYBASE_diff`, which ran with CDI `0xA9` (N2OCP=1).
  - Full sync: `:373` (DTM1 after `_full`, CDI `0x29`); `:387` and `:389` (DTM2 and DTM1 around the settle pass);
    `:358` (DTM2 in each `_normal` conditioning pass).
- Keep: `:256` (the white DTM1 that `_full` draws from) and the init fill `:175-178`.
- Test: the X3 test inside `run_uc8253_power.py`.

- [ ] **Step 1: write the failing test.**
  - After an AA base transition (the path that logs `X3_GRAYBASE_diff`): no `0x10` write between that refresh and
    the next gray plane write.
  - After a full sync: DTM1 is written once (the `0xFF` fill), and DTM2 once per refresh that needs new data.
    Conditioning passes and the settle pass send none.
- [ ] **Step 2: run it and see it fail.** Expected: extra `0x10`/`0x13` writes counted.
- [ ] **Step 3: implement.**
  - Commit A takes `:471`.
  - Commit B takes the full-sync uploads. Replace the comment at `:364-372` that says "a full sync keeps the
    upload" with the N2OCP reason.
- [ ] **Step 4: run every runner.** Each exits 0.
- [ ] **Step 5: commit.** A: `perf(x3): skip the old-plane upload after the gray base`. B:
  `perf(x3): let n2ocp carry the full sync's planes`.
- [ ] **Step 6: device gate (X3, app1).**
  - For commit A: 50 AA page turns, in each AA mode, in a text book with images. Reader → sleep and Home → sleep in
    both AA modes (the 2026-11-08 cases). Compare photos with master.
  - For commit B: Screen Repair ×5, sleep screen ×5, and the first refresh after boot. The 10 FAST turns after each
    must be clean ("first differential after a full garbles", `:383`).
  - Record the `X3_DRF_*` times.
  - B can fail while A passes: then merge A alone.

### Task 8: idle power-off on the X4, X4 Pro and X4 Classic (S1677-01, F4)

**Files:**
- Modify (SDK): `Uc8179Driver.h` and `.cpp`: add the `powerOffBetweenFrames(EpdBus&)` and `beginPowerOn(EpdBus&)`
  overrides.
  - `powerOffBetweenFrames` returns if `_pendingRefresh` or `!_isScreenOn`. Otherwise it sends POF, waits with tag
    `" 8179_IDLE_POF"`, and clears `_isScreenOn`. Pattern: `Uc8253X3Driver.cpp:698-707`.
  - `beginPowerOn` returns if `_isScreenOn` or `_pendingRefresh`. Otherwise it sends `cmdNoWait(CMD_POWER_ON,
    " 8179_PON")` and sets `_isScreenOn`. Pattern: `Uc8279X4Driver.cpp:402-406`.
- Modify (firmware): `lib/hal/HalCapabilities.h:255-274`.
  - `powersPanelOffWhenIdle()` adds `Board::XteinkX4`, `XteinkX4Pro` and `XteinkX4Classic`.
  - `panelIdlePowerOffAfterMs()` gives them 120000 (D3).
  - Rewrite the comment above them for the new boards. The SSD1677 driver already has both hooks
    (`Ssd1677Driver.cpp:795-828`). The UC8279 X4 driver has no power-off and stays as it is (`uc8279-n2ocp.md`).
- Test (SDK): `test_pro.cpp`.

- [ ] **Step 1: write the failing tests.**
  - `testUc8179IdlePowerOff()`:
    - After `begin`, a FULL, then a FAST with `turnOff` false: `powerOffBetweenFrames` writes one `0x02` with one
      wait, and `!_isScreenOn`.
    - A second call writes nothing.
    - `beginPowerOn` writes one `0x04` with `noWaits == 1`.
    - The next FAST writes no second `0x04`, and `lastRegister(bus, 0xE5) == 0x5A`: still a FAST, Review Focus 2.
  - `testSsd1677IdlePowerOff()`:
    - After a FAST with `turnOff` false, `powerOffBetweenFrames` writes `0x22 = 0x03`.
    - The next FAST writes `0x22 = 0xFC` once and no `0xD7` (no HALF).
- [ ] **Step 2: run them and see them fail.** Expected: the base no-ops leave `0x02`/`0x04` uncounted. The SSD1677
  test may already pass; keep it as the pin.
- [ ] **Step 3: implement the SDK hooks.** Commit `feat(uc8179): power the panel down between frames`.
- [ ] **Step 4: run every runner.** Each exits 0.
- [ ] **Step 5: make the firmware change.** Build `default` and `gh_release`. Commit
  `feat(power): idle panel power-off on the x4 family`.
- [ ] **Step 6: device gate (C3 X4 with SSD1677).**
  - Open a page and wait 2 min 10 s. The log shows the power-down.
  - Turn a page: FAST, as clean as any other turn.
  - Repeat 10 times, and once more after the frontlight drawer or a menu.
  - Record the time from key to the `refresh` wait line against master.
  - If a meter is at hand, measure battery current idle on a page before and after the power-down. If not, the PR
    quotes the sheets' figures as figures from the sheets (2.0 mA typ SSD1677; up to 4 mA UC8179 against about
    26 µA).
  - Same run on an X4 Pro or UC8179 X4 if one is at hand. If not, the UC8179 part goes in as host-tested only, and
    the PR says so.
  - **Static-page drift check** (added 2026-12-03, `docs/superpowers/specs/2026-12-03-display-datasheet-review-upstream-commits.md`): leave one text page
    shown with the rails off for 30 minutes, and overnight if possible, and compare it with a photo taken right
    after the power-down. Free-Ink moved the EEGO A4 from deep sleep to an idle POF because, with the rails off,
    static pages "drift and get dirty" (9371f111). A page that drifts is a stop.

### Task 9: Picco SE0400 powers on early and does not wait for power-off (S2677-01)

**Files:**
- Modify (SDK): `Ssd2677Driver.h` and `.cpp`.
- Test (SDK): `test_picco.cpp` (`run_picco.py`).

**Interfaces:**
- `void beginPowerOn(EpdBus& bus) override`:
  - Returns on the Sticky (`isSticky()`: its waveform change resets the chip and would lose the PON), and when
    `!_needsPowerOn`.
  - Otherwise: `settle(bus)`, then `bus.cmdNoWait(CMD_POWER_ON, " SSD2677 early power-on")`, then
    `_needsPowerOn = false`.
- `void powerOffNoWait(EpdBus& bus)`, private:
  - Returns if `_needsPowerOn`.
  - Otherwise: `0x02` with `0x00`; `_needsPowerOn = true`; `_refreshInFlight = true`; `_refreshStartMs = millis()`.
  - This is the pattern at `:1287-1295`, which then calls it.
- `finishRefresh()` calls `powerOffNoWait()` where it called `powerOff()`.
- `deepSleep()` calls `settle(bus)` after `powerOff(bus)` and before `0x07`.

- [ ] **Step 1: write the failing tests.**
  - `testSe0400PageTurnPower()`. Set `setReaderRefresh(true)`, then display and finish a reader page.
    - No wait is recorded after the `0x02` write: `busyWaitWriteCounts` and `refreshWaitWriteCounts` hold no index
      past it.
    - `beginPowerOn` then writes one `0x04` with `noWaits == 1`, after a wait for the POF.
    - The next page writes no second `0x04`.
  - The same on the Sticky (`run_picco.py`'s `sticky` run, or `test_sticky_ssd2677.cpp`): `beginPowerOn` writes
    nothing.
  - `testSe0400SleepAfterPage()`: right after a reader page, `deepSleep` records a wait between the `0x02` write and
    the `0x07` write (Review Focus 4).
- [ ] **Step 2: run them and see them fail.** Expected: a wait after `0x02`; no `0x04` from `beginPowerOn` (base
  no-op).
- [ ] **Step 3: implement.**
- [ ] **Step 4: run `run_picco.py` and `run_pro.py`.** Each exits 0.
- [ ] **Step 5: commit.** `perf(ssd2677): power the picco on early and off without waiting`.
- [ ] **Step 6: device gate (retail Picco SE0400, COM9, stock-table flashing only).**
  - Read the `SSD2677 power on`, `early power-on` and `power off` lines.
  - 20 page turns: compare key-to-image with master, from `BTN` timestamps to the `refresh` line.
  - AA pages, a menu over a page, and sleep → wake ×10, each clean.

### Task 10: Murphy cuts the per-refresh post-reset settle (M-1, step 1)

**Files:**
- Modify (SDK): `Uc8253MurphyDriver.cpp:221`, `:302` and `:357`, where `bus.reset(200)` becomes
  `bus.reset(kRefreshResetSettleMs)`, with `constexpr uint16_t kRefreshResetSettleMs = 0;`.
  - The reset itself stays: its comment at `:215-220` cites a half-latch seen on the device.
  - `begin()` (`:192`) keeps 200.
  - The UC8253c sheet asks for more than 1 ms after reset (p. 44). `EpdBus::reset()` already holds 10 ms high before
    its BUSY wait (`EpdBus.cpp:222-230`).
- Test: `test_uc8253_murphy.cpp`. The bus stub it compiles against discards `reset()`'s argument
  (`pro_stubs/EpdBus.h:66`). Add `std::vector<uint16_t> resetSettles` there and record into it.

- [ ] **Step 1: write the failing test.** A FAST, a rest-text pass and a cold gray pass each record a reset with
  settle `0`. `begin` records `200`.
- [ ] **Step 2: run `run_uc8253_murphy.py` and see it fail.**
- [ ] **Step 3: implement, run, commit.** `perf(murphy): drop the per-refresh reset settle`.
- [ ] **Step 4: device gate (Murphy COM10, app1).**
  - 20 FAST turns cold (just after wake) and 20 warm, plus 5 gray pages.
  - On each, look for the half-latch: the previous frame bleeding through, or a flash that does not settle.
  - Record the FAST wait times. Expected: about 720 → 520 ms (M-1).
  - **If the symptom shows:** try 50 once. If it shows at 50 too, close the branch and record both in
    `murphy-reset-per-refresh.md`.

### Task 11: X3 drops its fixed waits (X-2, F7 for the X3)

**Files:**
- Modify (SDK): `Uc8253X3Driver.cpp`:
  - `:341`: remove `if (!fastMode) delay(200);`. `waitRefreshComplete` and the POF `cmdNoWait` already cover the
    sheet's BUSY rule (UC8179c p. 46).
  - `:186`: `bus.reset(50)` becomes `bus.reset(0)` (p. 6: 50 µs low; p. 43: more than 1 ms after; `reset()` holds
    10 ms).
- Test: the inline test in `run_uc8253_power.py`. Its stubs discard both values (`delay()` at `:30`, `reset(int)` at
  `:81`). Record them into `std::vector<unsigned long> g_delays` and `std::vector<int> g_resets`.

- [ ] **Step 1: write the failing tests.**
  - A HALF records no `200` in `g_delays`.
  - `begin` records `0` in `g_resets`.
- [ ] **Step 2: run them and see them fail.** Run `run_uc8253_power.py`.
- [ ] **Step 3: implement.**
  - Commit A: the delay. `perf(x3): drop the fixed wait after a non-fast refresh`.
  - Commit B: the reset. `perf(x3): shorten the wake reset settle`.
  - The runner exits 0 after each.
- [ ] **Step 4: device gate (X3, app1).**
  - For A: 10 cadence HALFs in reading, Screen Repair ×5, and the first refresh after boot. The FAST right after each
    must be clean: the `:383` "first differential after a full garbles" effect must not come back.
  - For B: sleep → wake ×20. The first paint after each wake is correct.
  - Record the `X3_DRF_half` to next-ready times, and the wake-to-first-paint times.
  - Each commit stands or falls alone.

---

## After each merge

- Delete the future_work item a task closes, and add a file for any follow-up it found.
- Update the memory note `display-datasheet-review-2026-12-03` with what landed and what failed.
