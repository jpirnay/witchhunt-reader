# E-Ink Controllers

A contributor's overview of the panel controllers this firmware drives: which board carries which,
how the drivers are organised, and the hardware facts that shape the display code. It is not a driver
manual; the driver headers are. Where each controller keeps its previous frame, and what a grayscale
pass leaves behind on each, is in [secondary-buffer-management.md](../secondary-buffer-management.md).
The T5S3 panel has its own reference: [lilygo-t5s3-display-stack.md](../lilygo-t5s3-display-stack.md).

---

## Where the code lives

- `freeink-sdk/libs/display/FreeInkDisplay/`: the display facade `freeink::FreeInkDisplay`
  (`include/FreeInkDisplay.h`). It owns the framebuffers and delegates every panel operation to a
  `PanelDriver` (`src/driver/PanelDriver.h`), one driver per controller in `src/driver/`.
  `include/EInkDisplay.h` is only a compatibility alias (`using EInkDisplay = freeink::FreeInkDisplay;`)
  so that code written against the old name still builds.
- `freeink-sdk/libs/hardware/BoardConfig/include/BoardConfig.h`: the board profiles, and the mapping
  from each `-DFREEINK_DEVICE_*` build flag to the set of drivers that is linked (`FREEINK_DRIVER_*`).
- `lib/hal/HalDisplay.{h,cpp}`: the only firmware code that talks to the facade. Everything above it
  goes through `GfxRenderer`.

---

## Boards, controllers and drivers

| Board | Build env | Panel | Controller | Driver |
|---|---|---|---|---|
| X3 | `default` (ESP32-C3) | 792×528 | UC8179c (the SDK calls it UC8253; see [Sources](#sources)) | `Uc8253X3Driver` |
| X3, newer units | same | same | UC8279d | `Uc8279Driver` |
| X4 | `default` (ESP32-C3) | 800×480 (GDEQ0426T82) | SSD1677 | `Ssd1677Driver` |
| X4, newer units | same | same | UC8179 or UC8279 | `Uc8179Driver`, `Uc8279X4Driver` |
| X4 Pro | `x4pro` (ESP32-S3) | 800×480 | SSD1677, UC8179 or UC8279 | the same three |
| LilyGo T5S3 | `lilygo_t5s3` (ESP32-S3) | ED047TC2, 960×540, 16 grey levels | none: [SQUID](https://github.com/Tcenova/squid) drives the parallel panel through the S3's LCD_CAM, GDMA and MCPWM | `SquidDriver` |
| Murphy M3 | `murphy` (ESP32-S3) | 416×240 | UC8253 | `Uc8253MurphyDriver` |
| BOOX Picco | `picco` (ESP32-S3) | 800×480 | SSD2677 with the SE0400NQW47 panel, SSD1677 with the others (the driver probes the panel ID) | `Ssd2677Driver`, `Ssd1677Driver` |
| X4 Classic | `x4c` (ESP32-S3) | 800×480 | SSD1677, UC8179 or UC8279 | `Ssd1677Driver`, `Uc8179Driver`, `Uc8279X4Driver` |
| Seeed reTerminal Sticky (experimental) | `sticky` (ESP32-S3) | 800×480 | SSD1677 | `Ssd1677Driver` |
| EEGO Reader A4 | `eego_a4` (ESP32-S3) | 768×552 | UC8279C | `Uc8279cA4Driver` |

The `default` binary serves both the X3 and the X4. At boot `HalGPIO::begin()` tells the two apart,
then `freeink::applyXteinkDisplayController()` probes the display bus (a register readback the
SSD1677 does not answer) to find which controller this unit carries; on the X4 Pro and X4 Classic
`HalDisplay::startPanel()` (called via `startBesideCard()` or `begin()`) runs the probe.
`FreeInkDisplay::selectDriver()` then picks the driver from `BoardConfig::ACTIVE.displayController`
and the panel selection (`setDisplayX3()`).

To find out which controller a unit has: Settings > System Information shows it, and the refresh
waits in the serial log name it: `X3_DRF…` (the X3's UC8179c), `8279_…` (UC8279d), `refresh` (SSD1677),
`8179_…` (UC8179), `8279x4_…` (UC8279 X4), `M3_DRF` (Murphy UC8253), `A4 refresh` (EEGO A4 UC8279C),
and `SSD2677 …` (Picco SE0400).

The SDK has more drivers (`Ed2208M5Driver`, `EpdiyDriver`, `It8951Driver`, `M5OfficialDriver`,
`PaperMonoDriver`, `Uc8179E1001Driver`) for boards this firmware does not build for. `LgfxEpdDriver`, on LovyanGFX's
`Panel_EPD`, drove the T5S3 up to and including release 2.60. It is now only in the comparison build
`lilygo_t5s3_lgfx`.

---

## The two controller families

### SSD1677 (Solomon Systech)

- Two RAM planes, BW (`0x24`) and RED (`0x26`), 48,000 bytes each.
- A differential (FAST) refresh compares BW, the new frame, against RED, the previous frame. **The
  host keeps RED current** unless RAM ping-pong is on (below): each FAST writes the new frame to BW and the
  facade's previous frame (`prev`, the secondary framebuffer) to RED. That is why this is the one controller
  where releasing the secondary buffer affects fast refresh.
- **RAM ping-pong** (`0x37` byte F bit 6, read back with `0x2D`; P 30/47, P 32/47) makes the controller
  leave the new frame in RED after a mode-2 update, the FAST. It is the counterpart of the UC81xx
  N2OCP below, and the panel's OTP sets it or not. On the X4 we tested it is on. Cleared by hand, FASTs
  that left RED to the controller put the page before back on the glass (#1067). On the X4,
  `Ssd1677Driver::enableRamPingPong()` reads `0x2D` at `begin()` and, when the OTP leaves the bit off,
  writes `0x37` back with the bytes as read and only that bit set; the boot log's
  `SSD1677 display options` line gives the bytes and the outcome. The X4's camera test (2026-12-11) showed that
  ping-pong **swaps** the planes after each mode-2 update, the custom-LUT refresh included, so RED is the frame
  just shown. Where the bit reads back on, the driver leaves RED to the controller (`FastBaseline::OldPlaneKept`)
  and writes it from `prev` only where the facade does not know it current; `fastRefreshNeedsHostFrame()` is
  then false and the boot log says `FAST baseline: the controller's own`. Record:
  `docs/design/x4-ram-ping-pong.md`. When `powerOffAfterRefresh()` (Sunlight Fading Fix) runs while
  `planesDiffer` is true (#1150), the driver writes the BW plane before powering off so the controller
  keeps a clean ping-pong baseline across refreshes.
- **SSD2677 (Picco SE0400):** `Ssd2677Driver` shares the Solomon Systech two-plane model (BW/RED)
  with Picco-specific OTP/LUT handling and single-push `RestTextCodes.h` text AA (`lut_picco_se0400_text_rest`).
- HALF and FULL set `CTRL1_BYPASS_RED` (`0x21` = `0x40`), so RED is ignored, and write both planes.
- Refreshes run the built-in OTP waveforms, chosen by the update-sequence byte (`0x22`); the X4
  profile uses `0xFC` for FAST, `0xD7` for HALF and `0xF7` for FULL. A custom 105-byte LUT (`0x32`)
  is loaded only for grayscale.
- Temperature: init selects the internal sensor (`0x18` = `0x80`), which FAST and FULL load. HALF
  and the grayscale LUT path write a forced temperature to `0x1A` instead (`halfRefreshTemp`,
  `0x5A` = 90 °C; SSD1677 P 18/47, P 26/47), which picks the OTP range and is not a measurement.
- BUSY is high while busy.

### UltraChip UC81xx (UC8253, UC8279d, UC8179, UC8279, UC8279C)

- Two RAM planes, DTM1 (`0x10`, "old") and DTM2 (`0x13`, "new"), one framebuffer each.
- **The controller can keep its own baseline:** with CDI N2OCP set (bit 3, off by default; UC8179c
  p. 27) it copies DTM2 to DTM1 after a refresh, so DTM1 holds the displayed frame. The X3 and UC8179
  drivers set it (CDI `0x29` and `0xA9`); the UC8253c has no such bit, and we have no UC8279 sheet to
  check the UC8279 drivers' values against. The driver writes DTM1 back in `displayFinish()`; the X3
  driver (`Uc8253X3Driver`, though the original X3's chip is a UC8179c) does so only after a full
  sync, because after a FAST, HALF or one-pass refresh N2OCP has already put the frame there (#860,
  from Free-Ink/freeink-sdk#220). The host's `prev` is ignored, except by the Murphy's
  `Uc8253MurphyDriver`, which writes `prev` into DTM1 for a FAST and takes a full refresh without it.
- CDI (`0x50`) chooses whether a bank selects per pixel on (old, new) or ignores the old plane.
- Waveforms: UC8253 loads five LUT registers per bank (VCOM, WW, BW, WB, BB at `0x20`-`0x24`).
  UC8179 runs the OTP waveforms. Its init writes PSR, TRES, GSST, PFS, the booster (BTST) and the
  gate scan; it writes neither PLL nor VCOM_DC. Only the direct-grayscale loader sets those, and
  the AA path switches PLL to 40 Hz around a slower image waveform. The UC8279 drivers load raw OEM
  banks for grayscale (XTF_AA and XTF_PRE_BW_MID, plus XTH4 on the UC8279d).
- Forced temperatures: the UC8179 driver sets CCSET TSFIX and writes TSSET before every refresh
  (`0x1E` = 30 °C for a full refresh, `0x5A` = 90 °C for a fast one; UC8179c p. 38-39, p. 48), and
  so does the UC8279 X4 driver; the X3's UC8279d driver writes them only for AA preconditioning.
  These pick an OTP waveform range and are not
  measurements. No driver reports the panel's temperature to the firmware.
- Partial-window commands PTL (`0x90`), PTIN (`0x91`) and PTOUT (`0x92`) exist. The drivers use them
  for whole-panel partial refreshes and windowed grayscale preconditioning. Of the drivers our
  builds link, the SSD1677 and the UC8279 X4 drivers implement a real `displayWindow()` (the UC8279
  one is Free-Ink/freeink-sdk#91); the others inherit the base, which refreshes the whole panel with
  FAST. A windowed refresh saved little on either: see
  [future_work/display-and-refresh.md](../future_work/display-and-refresh.md#windowed-refresh-capability-query-alignment-baseline).
- BUSY is low while busy.

The six shipped UltraChip drivers (`Uc8253X3Driver`, `Uc8279Driver`, `Uc8179Driver`, `Uc8279X4Driver`,
`Uc8253MurphyDriver`, `Uc8279cA4Driver`) are separate because their bring-up and their banks differ,
and so does the meaning of each refresh mode: HALF, for example, is a different waveform on every one
of them. The per-driver table is in [secondary-buffer-management.md](../secondary-buffer-management.md).

### Grayscale on both families

Both families produce four grey levels from the two planes; a grayscale waveform reads them together.
The firmware writes planes in two encodings (overlay masks for text anti-aliasing, absolute planes for
images), and each driver translates them into its controller's selector pattern. See
[grayscale-aa-rendering.md](../grayscale-aa-rendering.md).

---

## RAM retention and sleep

From the datasheets:

- **SSD1677:** deep sleep (`0x10` + `0x03`; the sheet defines no other value, though the Picco's panels
  send `0x01` as stock does) does not keep RAM ("Cannot retain RAM data"); waking needs
  a hardware reset and the full init. The SW reset command (`0x12`) leaves RAM alone. After boot or
  wake the driver promotes the first paint to an absolute refresh, because RED no longer describes
  the glass.
- **UC81xx:** power-off (POF, `0x02`) keeps both planes and the registers until VDD goes away; deep
  sleep (DSLP, `0x07` + check code `0xA5`) does not, and needs a hardware reset to exit. The drivers
  use POF to power the panel down between refreshes when asked, so DTM1 stays valid as the baseline;
  device sleep sends DSLP.

---

## Adding or changing a driver

- Implement `PanelDriver` and report capabilities truthfully: `supportsAsyncDisplay()` must agree with
  what `displayStart()` returns, and `grayscaleCapabilities()` must list only what the driver does.
  Callers branch on these, so changing one changes behaviour
  (see [lilygo-t5s3-display-stack.md](../lilygo-t5s3-display-stack.md), section 7).
- `cleanupGrayscaleBuffers(bus, nullptr)` means "there is no baseline": drop the synced claim and take
  a clean sync on the next push.
- Track greys left on the glass by a gray waveform. Restoring controller RAM does not clear them;
  only a waveform that drives every pixel does (`_grayOnGlass` in `Uc8253X3Driver`).
- On a UC8253, a refresh leaves DTM1 and DTM2 trading roles until the next reset, which the datasheet
  does not say. Planes written after a refresh with no reset in between have to go through the other
  register, or the two selectors that differ between the planes trade places
  (`Uc8253MurphyDriver::displayGray`, measured with `tools/camera-lab`).
- In `displayGrayscaleBase()`, treat a Half or Full fallback as a floor, not a hint (`Uc8179Driver`).
- Link the driver in `BoardConfig.h` (`FREEINK_DRIVER_*`), select it in
  `FreeInkDisplay::selectDriver()`, and add the controller to `displayControllerName()` in
  `src/SystemStatus.h`.
- Add host tests next to the existing ones in `libs/display/FreeInkDisplay/test/host/`
  (`run_pro.py`, `run_uc8253_power.py`, `run_uc8279.py`).

---

## Sources

Local copies of the controller datasheets, with where and when each was fetched, are in
[docs/vendor/](../vendor/README.md). The UC8253c sheet there covers the Murphy M3's controller. For the X3 use
the UC8179c sheet: the X3's chip matches its command layout and channel count, not the UC8253c's
([X3 section](../vendor/README.md#xteink-x3-use-the-uc8179c-sheet)).

- SSD1677 datasheet, Solomon Systech, Rev 1.0, Nov 2018: DC characteristics (deep sleep current,
  "Cannot retain RAM data"), SW Reset ("RAM are unaffected by this command"), initialisation flow.
- UC8179c datasheet v0.6, UltraChip: POF ("register data will be kept until VDD turned OFF or Deep
  Sleep Mode"), DSLP.
- UC8151d datasheet v0.6, UltraChip / Adafruit: SHD_N bit, Deep Sleep Mode, register retention.
- Good Display application note *Driving Epaper Display with Low Power Consumption*: standby vs deep
  sleep RAM retention ("IC data cannot be saved"); GDEQ0426T82 product page (confirms the SSD1677).
