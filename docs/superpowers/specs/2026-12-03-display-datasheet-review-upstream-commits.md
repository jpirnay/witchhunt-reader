# Upstream FreeInk display commits vs the datasheets (witchhunt aa0074c6 vs upstream fe8d01fd), and CrossPoint #4608

Background-agent review, 2026-12-03, saved by the main session. Read-only: nothing built, flashed or run. Sheet pages
are PDF page numbers (in `ssd1677.pdf` the PDF page is the printed page minus 1). SDK paths are under
`libs/display/FreeInkDisplay/src/` unless stated. wh = `origin/witchhunt`, up = `upstream/main`.

**What decides relevance.** Our firmware never starts an Overlay gray session. The only `displayGrayscaleBase` call
is `GrayscaleMode::Absolute` (`lib/hal/HalDisplay.cpp:719`). Upstream's one-pass "charge-map" text in `Ssd1677Driver`
and `Uc8279X4Driver` starts only from `beginGrayscale(Overlay)` while `_readerRefresh` is set (wh
`Uc8279X4Driver.cpp:629-632`, wh `Ssd1677Driver.cpp:1117`). Witchhunt carries that code; our firmware never reaches
it. Our X4 Pro UC8179 has its own path: `setOnePassText` → `displayGrayFrameStart` with `RestTextAa` (wh
`Uc8179Driver.h:14-15`, `:137`).

## Ranked summary

| # | Commit(s) | Boards / controller | In wh? | Reached by our firmware? | Verdict | Recommendation |
|---|---|---|---|---|---|---|
| 1 | 39ddb4db VER-only detection of BOE panels | X4 Pro; also the X4 C3 probe path; UC8179/UC8279 | no | yes, every boot | commands sheet-backed; ID table is vendor information | Adopt (clean cherry-pick); run on an X4 Pro with BOE glass |
| 2 | c0d0c5d5 + 260213d9 (+bbefe119) deferred DTM1 restore | X4 Pro UC8179 | no; our text path is our own | the idea applies to our `finishTextFrame` | sheet-backed | Port the idea, then test on an X4 Pro. Corrects F2 |
| 3 | CrossPoint #4608 | X4 Pro UC8179 and UC8279 | n/a | not exposed today; the code sits unused in wh | see below | No fix now; one check on our UC8179; do not port CrossPoint's Overlay call |
| 4 | 5cc4da3c UC8279 text bank by variant | X4 Pro / X4C UC8279 | no (old line at wh `Uc8279X4Driver.cpp:762`) | no | sheet-silent; sibling inference | Adopt at the next resync |
| 5 | fe8d01fd no gray window refresh | UC8179 / UC8279 | no (wh UC8279 keeps it, `:719-722`) | no | consistent with the sheet | Adopt at resync |
| 6 | ffbb9a24 hold gray, Half on leaving the reader | X4 Pro / X4C, all three | no | no | mechanism sheet-backed; waveform device-observed | Do not adopt (UC8179 half reverted next day) |
| 7 | e06a010f + 52287edb deferred SSD1677 RED restore | Picco DEPG, Sticky, X4 Pro/X4C SSD1677 | no | no | sheet-backed | Adopt at resync for parity |
| 8 | a666c926, 0ca892aa Picco POF after every refresh | Picco SE0400 SSD2677 | yes | yes | sheet-backed | Already in; what S2677-01 critiques |
| 9 | EEGO A4 VCOM_DC / panel-power series | EEGO A4 UC8279C | yes | experimental | sibling inference | Already in; evidence for F3 and F4 |
| 10 | b53dc345 Sticky BUSY policy | Sticky SSD2677 | yes | experimental | sheet-silent; touches S2677-05 | Already in; check the post-reset wait on a Sticky |
| 11 | 74a36eff AW32001 charger | Picco | no | yes | not a display change | Adopt (outside this scope) |

## Commits not in witchhunt

### 39ddb4db (2026-11-27) Detect the X4 Pro BOE 4.28" panels from their VER ID alone

- Boards: X4 Pro (UC8179 id 0x40; UC8279 0x41/0x42). Also the X4 C3 path: `probeDisplayController` runs for every
  non-X3 Xteink board (up `XteinkDetect.cpp:381`, wh `:352`).
- Change: `verIsStockPanelId()` (`:137-139`) accepts VER `00 00 <id>` with `<id>` in the stock table (`:129-132`). Such
  an ID in pass 1 gets the 50 ms reset in pass 2 (`:290-293`). Two agreeing passes of that shape confirm a UltraChip
  part without the FLG check (`:301-302`). Commands unchanged (0x71, 0x70, 0xA2 when confirmed).
- Justification: Xteink's own identification reads VER only. A BOE panel whose FLG reads 00/FF, or BUSY_N clear
  right after reset, would be driven as an SSD1677 and show nothing. Preventive; names no failed unit.
- Sheet: UC8179c p.32: PROD_REV[23:0] (OTP 0x0BDD-0x0BDF), LUT_REV[23:0], CHIP_REV 0x0C. So byte 2 is PROD_REV[7:0];
  the commit still calls it LUT_VER. FLG default 13h (p.32), nothing about FLG right after reset. Reset 50 µs min
  (p.6), >1 ms before use (p.43); 50 ms complies. SSD1677 has no 0x70/0x71. Verdict: command use sheet-backed; the
  ID-to-part table is vendor information; UC8279 IDs are sibling inference.
- Relevance: not in wh (wh `:270` is the old pass-2 line). Runs on every X4 and X4 Pro boot.
- Our findings: F6 ("LUT_VER" naming; the 7th byte would add certainty). F1 (a newly promoted C3 X4 runs at 40 MHz).
  F7 (50 ms reset in the probe only).
- Recommendation: adopt; BOE units have shipped since late November 2026. Run on an X4 Pro with BOE glass.

### c0d0c5d5 + 260213d9 (2026-12-01; bbefe119 removes timers) X4 Pro text AA: deferred DTM1 restore

- Change (up `Uc8179Driver.cpp`): after a text page, cleanup no longer writes DTM1 = DTM2 = `high()`; it sets
  `_textAaRestoreOwed` (`:896`). `restoreTextAaBaseline()` (`:234-243`) writes DTM1 only (`~ink`), only before a Fast
  refresh (`display` `:250`, `displayStart` `:386`, base `:307`, `:327`, `beginGrayscale` `:638`). Full, Half, Direct
  rewrite DTM1 themselves. `finish()` runs during the waveform (`:767`). A 48 KB PSRAM hot mask replaces the
  per-pixel charge test (equivalent: threshold `_median + 11` after the median update).
- Justification: faster page turns; "every refresh path rewrites DTM2 before activation".
- Sheet: p.27-28 (DDX=01: LUT by OLD=DTM1, NEW=DTM2); p.15, p.12 (RAM and registers persist); p.46 (RAM ignored
  during a refresh; `finish()` sends nothing). Restore writes `~ink == hi`, same data as before. Sheet-backed.
- Relevance: wh's UC8179 text path is ours (`displayGrayFrameStart` `:856-910`, `finishTextFrame` `:912-930`). We
  already finish during the waveform (`:900`). We still write DTM1 and DTM2 after every text page (`:929-930`); our
  doc measured that reseed at 115 ms on the earlier port (`docs/grayscale-aa-rendering.md:259`). Our next text page
  rewrites both planes; our FAST is a whole-panel PTIN (`:485`) that rewrites DTM2; HALF and FULL seed DTM1.
- **F2 correction:** F2 says `finishTextFrame` "writes DTM1 and DTM2 with the plane DTM2 already holds". Wrong for
  the default `RestTextAa` build: DTM2 receives the rest/to-white code plane (`RestTextAa.h:112`, uploaded at wh
  `:875`), and `finish()` rewrites `high()`, the page's white plane (`RestTextAa.h:119`). Not duplicates; N2OCP would
  copy the code plane, not the page. Upstream's deferral is the approach that does not depend on N2OCP.
- Recommendation: port the idea, not the code. Defer the `:929` write to just before a FAST, drop `:930`; check
  `displayWindow` and XTF_PRE_BW_MID (`:580`) for reads of DTM2 outside the rewritten area. Test on an X4 Pro.

### e06a010f + 52287edb (2026-12-01) SSD1677 text AA: deferred RED restore

- Change (up `Ssd1677Driver.cpp`): cleanup defers the RED (0x26) write of `~ink` (`:1337`); `refreshReadsRed()`
  (`:824`) restores only for Fast, or any mode on black-pulse-clean boards; a window refresh always restores
  (`:1007`) and invalidates the text state; a compose failure restores (`:1151`); `finish()` during the waveform
  (`:1174`).
- Sheet: PDF p.14 (Table 6-5, RED + B/W select the LUT); PDF p.26 (0x21 bypass RAM as 0, used by HALF and FULL); no
  partial-scan command, so a window refresh compares the whole panel. Sheet-backed.
- Relevance: not in wh; wh's `textAa` exists for X4 Pro/X4C SSD1677, Sticky and Picco DEPG (`:446-449`, cleanup RED
  at `:1384`) but starts only from the Overlay `beginGrayscale` (`:1117`). Not reached. The X4 C3 allocates none.
- Recommendation: adopt at resync for parity.

### ffbb9a24 (2026-12-02) Hold gray pixels across page turns on X4 panels

- Change: X4 Pro/X4C pixels that stay gray get the hold code; hold LUT row sent as zero (SSD1677 row 1, up `:1164`,
  `:1372`; UC8179 LUTKW 0x22, later reverted). First Fast B/W after a text page becomes a Half (UC8179 up `:249`,
  `:385`; UC8279 `:320`, `:408`; SSD1677 `:853`).
- Justification: grays lightened over time; leaving the reader left a ghost.
- Sheet: PDF p.16 (zero VS bytes = VSS; UC8179 p.19-21 the same). Whether "nothing" suits the glass was observed on
  a device.
- Relevance: not in wh; not reached. 5cc4da3c removed the UC8179 hold-gray a day later.
- Recommendation: do not adopt.

### 5cc4da3c (2026-12-03) Fix X4 text waveform bank selection and hold-gray LUT

- UC8279 text bank QY only for variants 0x02/0x03, ZHX otherwise (up `Uc8279X4Driver.cpp:758`); before, ZHX only
  for 0x67-0x69, so BOE 0x41/0x42 and unknown IDs got QY. Reverts the UC8179 hold-gray.
- Sheet-silent (vendor mapping); UC8279 sibling inference. wh has the old line (`:762`), not reached.
- Recommendation: adopt at resync; required before anyone enables upstream's one-pass text on the UC8279.

### fe8d01fd (2026-11-30) Disable grayscale window refresh on affected drivers

- Removes `displayGrayscaleWindow`/`canUpdateGrayscaleWindow` from the UC8179 and UC8279 X4 drivers. Device-observed:
  grays outside the rectangle fade.
- Sheet: p.36 (PT_SCAN=1 scans outside the window too); p.28 (every pixel runs its code's LUT; outside pixels get
  the hold code, one white frame). Consistent.
- wh UC8179 has no such override; wh UC8279 still has it (`:719-722`), not reached; no gray-window call in our
  firmware. Recommendation: adopt at resync.

### 74a36eff (2026-12-03) Picco AW32001 charger

Charger status from an AW32001 (REG08) when the SGM41562 does not answer. Not a display change. Adopt, outside scope.

## CrossPoint #4608 (2.1.0rc release discussion)

- **Report A** (8w4fdj7hmg-boop, 2026-11-27, rc1/rc2, "uc8179"): heavy debris with AA on, worst on the home screen
  after leaving a book; persists across page turns; gone with AA off; back when AA is toggled on. Two maintainers
  with UC8179 units could not reproduce.
- **Report B** (wilk09, 2026-12-03, rc03, UC8279, AA on): background darkens with every page turn until fully gray.
  A maintainer: "noticed that too… working on this".
- SDK pins: CrossPoint 2.0.0 42d58daaa → 5e94fe74; 2.1.0rc tag d22703897 (2026-11-25) → de19f154; develop since
  ee5e25ea8 (2026-12-02) → ffbb9a24. That rc03 was built from develop with ffbb9a24 is unconfirmed.
- New for the X4 Pro in 2.1.0rc: one-pass ("immediate") text AA from SDK e020bd5d (+ 1dc35076, 6b78ed34, f2b70c1e,
  10591851, f7fa9b68). CrossPoint #4362 (5058eb436) turns it on: `ReaderRefreshScope` +
  `renderer.displayGrayscaleBase(mode)` (`src/activities/reader/ReaderUtils.h:214` at d22703897) →
  `beginGrayscale(Overlay)` → `_readerRefresh && _textAa.ready()`: the `X4ProTextAa` charge map on every X4 Pro AA
  page, all three controllers.
- Likely cause of A (inference, no device run): the charge-map one-pass path itself. A pixel that stays white gets
  only the hold code until its charge passes `_median + 11`, so a pixel left not quite white by a UI screen is not
  fully re-driven. Only with AA on; only from the first release carrying the path; upstream's own follow-up names a
  leave-the-reader ghost and forces a Half (ffbb9a24). Our lab found this pass's gray depends on where it starts:
  31 % from white, 0 % from black (`docs/grayscale-aa-rendering.md:225-233`).
- B: undecidable without the VER ID. Candidates: the rc03 UC8279 text bank (QY for all but 0x67-0x69, mismatching
  the ZHX overlay bank on BOE 0x41/0x42 or unknown IDs; fixed by 5cc4da3c after rc03), or hold drift built into the
  charge map. Ruled out: the c0d0c5d5 hot mask (equivalent) and hold-gray (never set for the UC8279).
- **Are we exposed?**
  - UC8179 X4 Pro: different code. Witchhunt uses `RestTextAa` (wh `Uc8179Driver.h:14-15`), switched per page by
    `OnePassTextScope` (`src/activities/reader/EpubReaderActivity.cpp:6727`) through `displayGrayFrameStart` (wh
    `:856`). After a non-clean B/W frame it drives every pixel of the next page
    (`docs/grayscale-aa-rendering.md:212-213`). Measured on one unit over 150 pages; the report-A sequence (book →
    home → book) was never run here.
  - UC8279 and SSD1677 X4 Pro / X4C: same code, not reached (wh `Uc8279X4Driver.cpp:616-632`, `:762`;
    `Ssd1677Driver.cpp:446-449`, `:1117`). Our firmware never calls the Overlay base (`lib/hal/HalDisplay.cpp:719`).
    The UC8279 has no one-pass hook in wh, so it runs two-pass AA.
  - X4 C3: no PSRAM, so the path does not exist there.
  - Latent risk: porting CrossPoint's `ReaderUtils.h:214` call would switch it on.
- Recommendation: do not port that call. Take 5cc4da3c and fe8d01fd at resync. Run report A's sequence with AA on
  for 30 pages on our X4 Pro UC8179.

## Already in witchhunt (controller changes only)

- **Picco SSD2677 (SE0400):** a666c926, 0ca892aa: POF after every refresh (stock: PON, 0x12, POF) plus an
  end-of-frame shutdown hook. SSD2677 P 18/35: POF keeps RAM and registers; sheet-backed. Reached: this is the
  ~230 ms blocking POF S2677-01 proposes to stop waiting for. Pixel-code packing and LUT phase changes (df3f41e4,
  780c823a, daa11e8f, 82e4a903, 77ae8c75, 684ea607, 634a3f8c, 855d7c99, 3b3fc7ee, 90808215, dee6b370, 1fae54be,
  d73c852c, 5c406229, 252e9bb0): no documented LUT register (S2677-03), so sheet-silent, device-observed.
- **Sticky SSD2677:** b53dc345: `ActiveLowReady` wait (1 ms settle, then wait while BUSY is low, without the 100 ms
  look for the busy edge); refresh waits keep the grace. The sheet marks BUSY_N "INVALID" until the OTP load ends
  (P 27-28/35, by column order). S2677-05: the 100 ms loop that covered that window is gone for Sticky command
  waits after reset. Check on a Sticky.
- **Picco SSD1677:** 7ca5f5c7 stops loading the 105-byte stock gray tables, which carry no voltages (PDF p.16: 0x32
  holds bytes 0-104; voltages are separate registers). Sheet-backed. 9326cb68, 0820e972, f8bd0918, ea37de45,
  49817ee1, 99809a0f: phases and voltage bits, sheet-silent.
- **X4 Pro / X4C / X3:** e020bd5d, 1dc35076, f2b70c1e, d72d5e1c, f7fa9b68, 10591851: the charge-map path; the UC8279
  writes a voltage block once before the first frame (sibling inference, relevant to F3); not reached. e60a34d9
  (ours): UC8279 image packet into the registers in the right order; reached. bde5bc5e: Direct mode, not reached
  (F8). d210ec21: reader waveform held one more refresh; reached on the Picco. eff79e8a: UC8279 window Fast falls
  back to whole panel while `_redriveAfterGray`; sheet-silent. c27da30d: upstream's "diagnostic rollback" of our X3
  driver, overridden in wh (`Uc8253X3Driver.cpp:196`, `:213`, `:698`); do not adopt.
- **Murphy (ours):** a4ed3d72, 8a3a63a7, 53d58b62 (no reset before the nudge: the 260 ms M-1 cites), f19e2a71,
  0021df0c.
- **EEGO A4 (UC8279C, experimental):** VCOM_DC 0x24 → 0x28/0x2B → 0x32 (8e057e39, ae5198d5, 8ae8191e, 249b934a),
  i.e. −1.90 V to −2.60 V by the UC8179c p.35 step (sibling inference); each move because the image fuzzed or grayed
  while idle: **device evidence for F3** that VCOM_DC matters on this family. Power policy: "always POF" (96672abf)
  → rails kept up (513b9fe8, 8ff2cec5); 500 ms before the idle POF (966c51c7); idle POF rather than deep sleep
  (9371f111). Reason given: with the rails off, static pages "drift and get dirty". **So F4, X-7 and S1677-01 tests
  must include a drift check on a static page.** Waveform and plane logic (a151950b, 07bcb251, a2c9dcb8, 7a143567,
  995d9bd5, 0f79ea89, d034b070, 274b28a0, a26faa79, 91a5c2d5): sheet-silent.
- **Not our boards:** 905fa80f (OnePage): its vendor reference uses 0xFC on every partial, weak support for
  S1677-02's caution about 0x1C. 5a38a50d (E1001).

## Skipped (no controller change)

bbefe119 (timers); cd33d80b, 5d1fc200, e93f9caa, ce8b86d9, abe62819, 40789eda (tests); b5f9f175 (unused LUTs);
aa1b9d9f (board rename); 36bbfc2f (controller-name API); 129f545e (null guards; X4C MTP dump re-drives its pins);
a5d5332e (API); 0dbf8cc5 (start/finish split, same commands); 6b78ed34, 10b7ae5a (CPU only); 3d0cacf1, 7156566a,
d141c8f4, 3ec9ad36, 9985ba64, cf64d605 (EEGO host work); 1e2823ad, 57936273, fcadb760, 3f3e4c11, c342aa58,
1132622c, 3c2078ba, f84a1230, 294dd6df, d69989f2, 45d63205, d183d0c5, ed7c5c3f, fc16fe8c, e5f99848, 984e9510,
1cf1a8b8, c30fc13f, 29ae30b4, 19767de1 (board config not related to the display).

## Could not verify

No device behaviour; which commit rc03 was built from and wilk09's panel ID; whether N2OCP copies under REG=1; the
Sticky BUSY line after reset; the SSD2677 figures (read by column order); wh's partial-window paths beyond the lines
cited.
