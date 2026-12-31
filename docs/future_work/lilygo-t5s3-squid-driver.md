# LilyGo T5S3: SQUID raw-parallel display driver

Status: ESP32-S3 prototype implemented and tested on a LilyGo T5-4.7-S3 Pro (`960×540` `ED047TC2`) since 2026-12-29;
the SDK side is merged into the fork's `witchhunt` branch, the firmware side into `master` (2026-12-31). An
extended reading session, other temperatures and battery use have not been tested. A code review and camera measurements on the
same day corrected several claims below; what they left open is in section 8:
- **SDK PRs, merged 2026-12-30 and 31:** [`jpirnay/freeink-sdk#77`](https://github.com/jpirnay/freeink-sdk/pull/77) (`feat/t5s3-squid-prototype` → `witchhunt`), [`#78`](https://github.com/jpirnay/freeink-sdk/pull/78) and [`#79`](https://github.com/jpirnay/freeink-sdk/pull/79) (section 3 item 12)
  - Key files: `libs/display/squid/` (a copy of [`jpirnay/squid`](https://github.com/jpirnay/squid), branch `witchhunt`: change squid there and copy it again, see `VENDORED.md` and section 5), `libs/display/FreeInkDisplay/src/driver/SquidDriver.{h,cpp}`, `libs/hardware/BoardT5S3/src/LilyGoT5S3SquidPanel.cpp`.
- **Firmware PR, merged 2026-12-31:** [`jpirnay/witchhunt-reader#1464`](https://github.com/jpirnay/witchhunt-reader/pull/1464) (`feat/t5s3-squid-prototype` → `master`)
  - Key files: `platformio.ini` (`[env:lilygo_t5s3]` SQUID default + `[env:lilygo_t5s3_lgfx]` `-DFREEINK_USE_SQUID=0` fallback, `custom_lto_exclude = ... squid`), `lib/hal/HalDisplay.{h,cpp}`, `lib/hal/HalPowerManager.cpp`, `src/SystemStatus.h`, `src/activities/reader/EpubReaderActivity.{h,cpp}`, `src/activities/reader/XtcReaderActivity.cpp`.

The LovyanGFX stack it replaced, now only in `[env:lilygo_t5s3_lgfx]`: [../lilygo-t5s3-display-stack.md](../lilygo-t5s3-display-stack.md).

Upstream references:
- [`Free-Ink/freeink-sdk#305`](https://github.com/Free-Ink/freeink-sdk/pull/305) — introduces `DisplayController::Squid`
  and `SquidDriver` for the Metalio E-Ink 4 Plus (`1216×684` raw parallel panel on ESP32-S31, ESP-IDF 6.1).
- [`Tcenova/squid#1`](https://github.com/Tcenova/squid/issues/1) — which of our changes its author would like, and how
  split (section 5).
- [`Tcenova/squid`](https://github.com/Tcenova/squid) (`add6a79`) — standalone C11 raw-parallel e-paper scan engine
  with `LCD_CAM` RGB + `GDMA` + `MCPWM` hardware timing, `(to, from)` waveform planning, ESP32-S3 Xtensa LX7 PIE SIMD
  assembly kernels (`src/arch/esp32s3/*.S`), and `TPS65185` power/VCOM calibration support.

---

## 1. Why replace LovyanGFX (`M5GFX` `Panel_EPD` + `Bus_EPD`) on the T5S3

The LilyGo T5S3 drives a controllerless `960×540` 8-bit parallel source/gate glass (`ED047TC2`) powered by a `TPS65185`
PMIC (`I2C 0x68`) and gated by a `PCA9535` I/O expander (`I2C 0x20`). Today it uses `LgfxEpdDriver`
(`freeink-sdk/libs/display/FreeInkDisplay/src/driver/LgfxEpdDriver.cpp`) over `M5GFX` `0.2.19` (`Panel_EPD` +
`Bus_EPD`). Two structural bottlenecks dominate refresh speed, ghosting behaviour, and memory use:

### 1.1 Per-scanline i80 CPU/ISR ping-pong (`21–30 Hz` actual vs `85 Hz` panel spec)

- `Bus_EPD` (`M5GFX/src/lgfx/v1/platforms/esp32/Bus_EPD.cpp:41-106`) wraps `esp_lcd_new_i80_bus` and calls
  `esp_lcd_panel_io_tx_color()` **once per scanline (`540×` per frame)**.
- `Panel_EPD::task_update` (`M5GFX/src/lgfx/v1/platforms/esp32/Panel_EPD.cpp:995-1062`) runs in a pinned FreeRTOS task.
  For every single line (`y = 0..539`), software converts pixels on the CPU (`blit_dmabuf`), busy-spins until the prior
  line's DMA ISR clears `_bus_busy` (`while (_bus_busy) taskYIELD();` in `Bus_EPD::writeScanLine`), toggles `EP_LEH` and
  `EP_CKV` by direct GPIO writes with `delayMicroseconds()`, and calls `vTaskDelay(1)` between frames.
- **Measured frame rate on T5S3** ([../lilygo-t5s3-display-stack.md](../lilygo-t5s3-display-stack.md), lines 191–214):
  **`33.1–46.7 ms/frame` (`~21–30 Hz`)**, ~3.3× slower than the `ED047TC2` nominal **`85 Hz` (`11.76 ms/frame`)**
  timing for which the vendor waveforms were characterized.
- **Shared-bus GPIO hack:** `esp_lcd_new_i80_bus` refuses `dc_gpio_num = -1`, so `LilyGoT5S3LgfxConfig.cpp:105-124`
  assigns `T5S3_LORA_CS` (`GPIO 46`) as a dummy `DC` output toggled on every scanline — a chip-select on the SPI bus
  shared with the SD card (`BoardT5S3Pins.h:35-43`).

### 1.2 Destination-only LUT (`[phase][to]`, 128-row total cap across all 5 banks)

- `Panel_EPD` holds no previous-frame ("from") buffer — only the 4-bpp target `_buf` (`259,200 B` PSRAM) and a 16-bit
  progress buffer `_step_framebuf` (`1,036,800 B` PSRAM, packing `4 bits target + 12 bits step index` for two pixels per
  `uint16_t`).
- Its `_lut_2pixel` table (`Panel_EPD.cpp:694-760`) is indexed only by `[step][target_pair]` and capped at **128 rows
  total across all five refresh banks combined** (`int16_t` index bias in `Panel_EPD.cpp:741`).
- Because a phase cannot know what tone is currently on the glass, `freeink-sdk/libs/hardware/BoardT5S3/tools/gen_ed047tc2_waveform.py`
  has to synthesize self-normalizing rail-slamming sequences from the `ED047TC2` impulse vector `L[0..15]`:
  - **FAST (`epd_fast` / `epd_fastest`):** `10` opposite-rail kick frames + `21` target-rail frames = **`31 frames`** →
    **`1,170–1,480 ms` measured** on T5S3 (`docs/lilygo-t5s3-display-stack.md:195-204`).
  - **HALF / FULL (`epd_quality` / `epd_quality`):** `W → B → W → target` = `3 × L[15]` = **`63 frames` at `24 °C`**
    (`72` cold; `42` warm, truncated from `57` to fit the 128-row cap) → **`2,640–2,950 ms` measured**, plus **`187 ms`**
    for `LgfxEpdDriver::normalizeForCleanBank()` (`LgfxEpdDriver.cpp:678-704`), which runs a dummy 5-frame `epd_fastest`
    pass before a clean refresh whenever `_step_framebuf` already holds the target nibbles.
- **Other current gaps** (`docs/lilygo-t5s3-display-stack.md:274-332`):
  - Temperature is read once at boot (`LilyGoT5S3LgfxConfig.cpp:283`) and frozen for the session.
  - `TPS65185` VCOM is hardcoded to `-1600 mV` (`LilyGoT5S3LgfxConfig.cpp:74`) with no per-panel calibration or NVS
    persistence.
  - Rail shutdown runs synchronously after every update (re-ramping `TPS65185` rails + `PWR_GOOD` wait on every rapid
    page turn), and `M5GFX` allocates **`~1.82 MB` PSRAM** (`_buf` 259 KB + `_step_framebuf` 1,037 KB + `FreeInkDisplay`
    gray8 canvas 518 KB) plus **`~29 KB` internal DMA SRAM** (`_lut_2pixel` 32 KB in PSRAM/heap + `2 × 960 B` line bounce).

---

## 2. SQUID architecture and T5S3 hardware mapping

### 2.1 How SQUID drives a parallel glass (`Tcenova/squid`)

1. **Continuous `85 Hz` RGB frame stream (`squid/src/esp32/scan_lcd.c`):**
   - Drives `LCD_CAM` in **RGB mode** (`lcd_ll_enable_rgb_mode(dev, true)`, `lcd_ll_enable_auto_next_frame(dev, true)`)
     instead of i80 mode.
   - Hardware continuously clocks `D0..D7` at `20 MHz` (`XCL` / `PCLK`), `XSTL` (`DE`, active low), `XLE` (`HSYNC`,
     active high, delayed 7 `PCLK` cycles into the line via `lcd_ll_set_hsync_position` to satisfy `~410 ns` `SPV` →
     `CKV` setup), and `SPV` (`VSYNC`, active low). No `DC` pin exists in RGB mode, freeing `GPIO 46` (`T5S3_LORA_CS`).
2. **Hardware-synchronized gate clock (`CKV` via `MCPWM`):**
   - An `80 MHz` `MCPWM` timer (`12.5 ns` resolution) generates the asymmetric `CKV` pulse (`high_ticks` + `low_ticks`)
     every line (`21.65 µs` period = `433` `PCLK` ticks: `9 + 4 + 240 + 180`, by squid's own `timing.c`).
   - `XLE` (`GPIO 42`) is routed back through the ESP32 GPIO matrix into `mcpwm_new_gpio_sync_src`, resetting the
     `MCPWM` counter to `0` on every `XLE` rising edge with zero software jitter. Outside scans `CKV` is disconnected
     from `MCPWM` and held high (`GPIO_LEVEL_HIGH`).
3. **Circular `GDMA` descriptor loop direct from PSRAM (ESP32-S31 only; the S3 streams through an internal-SRAM bounce
   ring instead, section 3 item 7, and takes about 34 `EOF` interrupts per frame plus `VSYNC`):**
   - Each buffered 2-bpp phase frame (`960 / 4 × 540 = 129,600 B`, `240 B/row`, 16-byte aligned) has a pre-built
     `GDMA` descriptor chain (`owner_check = false`). Vertical porch lines and clean/unchanged active rows point at a
     single shared internal-SRAM zero row (`hold_row`), cutting PSRAM read traffic to only dirty rows (`20 MB/s` peak
     during the `12 µs` active window, `11.1 MB/s` line average — well within ESP32-S3 80 MHz OPI PSRAM bandwidth).
   - Only **two IRAM ISRs fire per frame** (`~170 Hz` total vs `540+` round-trips per frame in `Bus_EPD`):
     - `on_decision_point` at 90% of active rows (`EOF` marker on row `486`), which atomically rewrites the vertical
       back-porch `tail_next_link` to advance to the next prepared phase, switch to an all-zero `0V` hold frame if the
       producer fell behind (`filler_frames`), or clear `auto_next_frame` after the trailing `null_frames`.
     - `lcd_interrupt_handler` (`LCD_LL_EVENT_VSYNC_END`), which marks completed slots free and wakes the worker task.
4. **True `(to, from)` waveform planner + ESP32-S3 PIE vectorization (`squid/src/core/`):**
   - Maintains `front` (`4-bpp`, `259,200 B`), `glass_state` (`4-bpp`, `259,200 B`), packed `(to << 4) | from`
     `transition_buffer` (`518,400 B`), and a 3-slot 2-bpp `frame_buffer` ring (`3 × 129,600 = 388,800 B`).
   - Tracks a dirty bounding box (`first_group..end_group`) per row and uses ESP32-S3 Xtensa LX7 PIE 128-bit
     `ee.vld.128.ip` / `ee.ldxq.32` / `ee.vzip.8` assembly (`squid/src/arch/esp32s3/build_transitions_s3.S` and
     `render_transitions_s3.S`) for 32-pixel-at-a-time transition generation and 2-bpp phase emission, lazily zeroing
     only clean horizontal margins on rendered rows instead of clearing entire frame buffers upfront.
   - Built-in `TPS65185` power manager holds rails live across reading turns with a **30 s idle timer** (dropping VCOM
     and panel outputs immediately after each scan while keeping the charge pumps warm, and shutting `PWRUP`/`WAKEUP`
     down cleanly on `turnOff` / sleep) and supports `ACQ` kick-back VCOM auto-calibration (`squid_calibrate_vcom`).

### 2.2 T5S3 pin, expander, and pixel-packing audit

Every high-speed scan signal on the T5S3 (`freeink-sdk/libs/hardware/BoardT5S3/include/BoardT5S3Pins.h:15-33`) is wired
directly to an ESP32-S3 GPIO (capable of `LCD_CAM`, GPIO matrix loopback, and `MCPWM`), while slow frame-envelope bits
sit on `PCA9535` Port 1 (`I2C 0x20`, `SDA=39`, `SCL=40`):

| SQUID signal | `ED047TC2` / T5S3 signal | Connection | Notes |
|---|---|---|---|
| `d[0..7]` | `EP_D0..EP_D7` | `GPIO {5, 6, 7, 15, 16, 17, 18, 8}` | `LCD_DATA_OUT0..7` |
| `xcl` | `EP_CKH` | `GPIO 4` | `LCD_PCLK` (`20 MHz` from `160 MHz PLL_F160M / 8`) |
| `xle` | `EP_LEH` | `GPIO 42` | `LCD_H_SYNC` + GPIO matrix `.flags.io_loop_back = 1` → `MCPWM` sync |
| `xstl` | `EP_STH` | `GPIO 41` | `LCD_H_ENABLE` (`DE`, active low) |
| `spv` | `EP_STV` | `GPIO 45` | `LCD_V_SYNC` (active low) |
| `ckv` | `EP_CKV` | `GPIO 48` | `MCPWM` operator output, idle high outside stream |
| *(freed)* | *(was dummy `DC` on `T5S3_LORA_CS`)* | `GPIO 46` | No longer touched by display scan |
| `xoe` + `mode` | `EP_OE` (`P10`), `EP_MODE` (`P11`) | `PCA9535 @ 0x20` Port 1 (`0x03`) | Toggled only in `set_panel_outputs()` before/after stream |
| `TPS65185` control | `PWRUP` (`P13`), `VCOM_CTRL` (`P14`), `WAKEUP` (`P15`), `PWR_GOOD` (`P16`) | `PCA9535 @ 0x20` + `TPS65185 @ 0x68` | Shared I2C bus with touch (`GT911`) & RTC (`PCF8563`); serialize under `BoardT5S3::ScopedI2CLock` |

**Pixel-pair bit order verified identical:**
- In `Panel_EPD.cpp:275,780-792`, `LUT_MAKE(d0, d1, d2, d3)` places pixel 0 (`x = 0`) in bits `[7:6]`, pixel 1 in
  `[5:4]`, pixel 2 in `[3:2]`, and pixel 3 (`x = 3`) in `[1:0]` of the byte driven onto `EP_D7..EP_D0`, with `0 = hold`,
  `1 = black (+15 V)`, `2 = white (-15 V)`.
- `squid_panel_ED047TC1` (`squid/src/core/panels.c:10-46`, `960×540`, `8-bit`, `20 MHz`, `85 Hz`) uses
  `SQUID_PACKING_FIRST_PIXEL_HIGH_BITS` (`squid_pixels.h:47`), which packs pixel 0 into bits `[7:6]`..pixel 3 into
  `[1:0]` with the exact same 2-bit drive codes (`00 = no-op, 01 = black, 10 = white`). No nibble or bit reversal is
  needed.

### 2.3 Measured latency and memory comparison (physical T5S3 smoke test)

| Metric | Previous T5S3 (`LgfxEpdDriver` + `M5GFX`) | SQUID on Metalio (`1216×684`, `freeink-sdk#305`) | SQUID on T5S3 (`960×540` `ED047TC2`, measured) |
|---|---|---|---|
| Frame scan period | `33.1–46.7 ms` (`21–30 Hz`) | `11.77 ms` (`85 Hz`) | **`11.776 ms` (`84.92 Hz` @ `20 MHz` `PCLK`)** |
| Boot two-pass `CLEAR` (`W + GC16`) | — | — | **`1,022–1,036 ms`** (`72` frames, `late = 0`; before section 3 item 13) |
| Fast B/W (`DU`) | — | `483 ms` | **`300 ms`** for a menu step (`23` frames, `pwr = 4–5 ms`, `late = 0`; section 3 item 15) |
| Single-push AA page turn | `1,170–1,480 ms` (`31` frames) | — | **`524 ms`** (`PARTIAL(GC16)`, `37` frames, `late = 0`, unlocked async overlap) |
| `HALF` (`FULL(GC16)`) | `2,640–3,137 ms` (`63` frames + `187 ms` re-tag) | `1,150 ms` | **`534 ms`** on a text page (`38` frames, `late = 0`) |
| Picture, also dithered in Dark Mode (`CLEAR`) | `~2.7–3.0 s` | — | **`1,009–1,020 ms`** (`75–76` frames, `late = 0`: section 3 items 9 and 11) |
| 2-bit XTC page | `~2.4 s` | — | **`1,009–1,010 ms`** with a large gray area (`CLEAR`, `73–76` frames, `late = 0`), else as a text page |
| Dark Mode page turn | — | — | **`502 ms`** with anti-aliasing, **`346 ms`** without (section 3 items 12 and 15) |
| Driver PSRAM footprint | `~1.82 MB` | `~2.28 MB` | **`1,518 KB` (`~1.48 MB`)** (+`518 KB` `gray8Canvas` only if borrowed) |
| Internal DMA/DRAM footprint | `~29 KB` (+32 KB LUT) | — | **`56,912 B`** (including `3 × 3,840 B` internal-SRAM `LCD_CAM` bounce ring) |
| `M5GFX` dependency on T5S3 | Required (`M5GFX @ 0.2.20`) | None | None (`[env:lilygo_t5s3_lgfx]` retains `-DFREEINK_USE_SQUID=0` fallback) |

Side by side on film, same app commit with either driver, same book, seven turns 4.5 s apart, from the button press to the
finished page as the camera sees it: text pages 0.48–0.69 s with SQUID against 0.80–1.17 s, pages with a picture 1.60 and
1.85 s against 2.76 and 2.87 s.

Refresh times are at 24 °C. After more than 30 s of reading the rails are down; the press powers them up (section 3 item
13), so such a turn takes no longer. The film is from before that item. The first figures taken (`DU` 26 frames,
`PARTIAL` 44, `CLEAR` 80) came from the 15–18 °C tables, which a false 0 °C reading had selected (section 3 item 3).

### 2.4 Feature parity & capability matrix (`LgfxEpdDriver` vs `SquidDriver`)

| Capability | Shipping LovyanGFX (`LgfxEpdDriver` + `M5GFX`) | SQUID Prototype (`SquidDriver` + `squid`) | Status |
|---|---|---|---|
| **Scan transport & timing** | `esp_lcd_new_i80_bus` per-scanline CPU/ISR ping-pong (`21–30 Hz`, `33.1–46.7 ms/frame`), dummy `DC` on `T5S3_LORA_CS` (`GPIO 46`) | Continuous `LCD_CAM` RGB + `MCPWM` `CKV` sync + 3-slot × 16-line internal-SRAM `GDMA` bounce ring (`84.92 Hz`, `11.776 ms/frame`), `GPIO 46` untouched | **Done & silicon-verified** |
| **Waveform model** | 1D destination-only `[step][to]` (`128`-row total cap across all 5 banks; synthesized rail-slamming kicks) | Full 2D `(from, to)` vendor `DU` / `GC16` tables + phase-run merging + dirty-row/span skipping + **128-bit Xtensa LX7 PIE SIMD** | **Done & silicon-verified** |
| **Async display overlap** | `Panel_EPD` task + `2 ms` `ingestDisplay()` yield; pre-rendered AA turns blocked synchronously under `RenderLock`; forced `syncWriteBufferFromActive()` copy | Prio-5 `squid_worker` + atomic busy flag; **both fresh and pre-rendered single-push AA turns overlap unlocked & off-bus** (`stagingWhileBusy = true`, `late = 0` under Background-C layout) | **Done & silicon-verified** |
| **One-pass / single-push text AA (EPUB & TXT)** | `supportsGrayFrame() = true` (`1,170–1,480 ms`) | `supportsGrayFrame() = true`, fused single-pass 32-bit `composeBwAndGrayToSquid4Bit()`, **`502 ms`** via `PARTIAL(GC16)` (`Off / On` in Settings because native 2D `GC16` lands full-quality AA in one pass) | **Done & silicon-verified** |
| **Dark Mode single-push AA** | `invertsGrayFrame() = true`, swaps the 2 fast-bank greys | `invertsGrayFrame() = true`, dedicated dark-background off-plateau tones (`moreInk = 12`, `lessInk = 5`) in single-push `GC16`; the edges of erased text are driven too (section 3 item 12) | **Done & camera-verified** |
| **Periodic clean (`HALF_REFRESH`)** | Full-screen flashing `epd_text` + `187 ms` `normalizeForCleanBank()` (`2,640–3,137 ms`) | `FULL(GC16)`, which drives white on white too. `CLEAN(GL16)` was tried in light mode: it never touches the paper, and old text stayed 4.2 % of black to white darker than clean paper; after `FULL` 0.4–0.5 % | **Done & camera-verified** |
| **16-level grayscale images (EPUB inline & PNG/BMP sleep covers)** | `kMayLendGray8Canvas` + `borrowGray8Canvas()` + plateau-skipping optical `buildGrayResponse()` + `epd_text` (`~2.7–3.0 s`) | `kMayLendGray8Canvas` includes `FREEINK_DRIVER_SQUID`; lazy `518 KB` `g_gray8Canvas`, bytes mapped evenly to the 16 codes (section 3 item 6) + `CLEAR` through black (`1,038–1,060 ms`, section 3 item 11) | **Done & camera-verified, sleep cover included** |
| **Direct 4-bit 16-gray API (`displayGray16Image`)** | Not implemented (`false`) | Implemented (`supportsGray16Image() = true`, nibble/polarity conversion + `PARTIAL`/`FULL`/`CLEAR`) | **Done** |
| **2-bit grayscale XTC / XTCH comics** | Two sequential refreshes (`B/W` + `displayGray` = `~2.4 s` with B/W flash) | Single-push staging in `XtcReaderActivity::renderPage()` (`GRAYSCALE_LSB` + `GRAYSCALE_MSB` + `BW` → one `displayGrayscaleFrame()`); a page with a large gray area (`GrayAreaFinder.h`) goes out as a `CLEAR` | **Done & camera-verified** |
| **Temperature compensation** | Read once at boot and frozen for the session | Re-read from `TPS65185` every 60 s, selecting among the tables of 7 bands (`15..38 °C`); the update line in the log names it | **Done; seen at 24 °C only** |
| **VCOM calibration** | Hardcoded `-1600 mV` | `TPS65185` `ACQ` kick-back auto-calibration on first boot (`-1610 mV` measured) persisted in `nvs/squid/vcom_mv` + `refreshVcom()` hook | **Done & silicon-verified** |
| **Rail hold & Sunlight Fading Fix** | Synchronous rail up/down on every refresh | `30 s` warm charge-pump hold (`VCOM` + `OE` dropped immediately after scan, `pwr = 4–5 ms` on reading turns) + immediate rail cut on `turnOff` / `powerOffBetweenFrames()` / `deepSleep()` | **Done (needs battery meter check)** |

---

## 3. ESP32-S3 silicon, SDK and panel traps uncovered (and how the prototype solves them)

`Tcenova/squid` (`2d2e9f859`) was developed against ESP32-S31 (RISC-V `Xespv`, AXI GDMA, `LCD_CAM` v2 with hardware
`trans_buffer`) on ESP-IDF 6.1, whereas Witch Reader builds T5S3 on **ESP32-S3 (Xtensa LX7, AHB GDMA, `LCD_CAM` v1)**
under `pioarduino` `55.03.311` (**ESP-IDF 5.5 + Arduino 3.3**) with `-flto=auto`. Static disassembly and physical T5S3
bring-up surfaced items 1 to 8, the review and the camera the rest:

1. **`MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA` returns `NULL` on ESP32-S3 (`squid/src/display.c:36`):**
   - On ESP-IDF 5.5 for ESP32-S3, PSRAM heap regions are not tagged with `MALLOC_CAP_DMA`, even though AHB GDMA streams
     directly from Octal PSRAM when `gdma_transfer_ability_t.access_ext_mem = true`.
   - **Fix:** Fall back in `allocate_image_memory()` to `heap_caps_aligned_calloc(64, ..., MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)`
     with 64-byte alignment (matching the maximum ESP32-S3 OPI Data-Cache line size for `esp_cache_msync`).
2. **ESP32-S3 vs ESP32-S31 `LCD_CAM` & `GDMA` register/HAL differences (`squid/src/esp32/scan_lcd.c`):**
   - **GDMA:** Replace `gdma_new_axi_channel` (8-byte aligned descriptors, `AXI_GDMA`) with `gdma_new_ahb_channel`
     (`GDMA_CHANNEL_DIRECTION_TX`, 4-byte aligned `dma_descriptor_align4_t`, `&GDMA`, `gdma_ll_tx_get_prefetched_desc_addr`,
     and channel priority `5` via `gdma_strategy_config_t` to minimize FIFO starvation risk).
   - **`LCD_CAM` RGB clocking & phases (verified via `xtensa-esp32s3-elf-objdump` on `libhal.a` / `libesp_lcd.a`):**
     - On ESP32-S3, `lcd_hal_cal_pclk_freq(&hal, 160000000, 20000000, ...)` writes `lcd_clkcnt_n = 7` and
       `lcd_clk_equ_sysclk = 0` directly; S31's manual `dev->lcd_clock.lcd_clkcnt_N` rewrite must **not** run on S3.
     - In RGB mode (`lcd_rgb_mode_en = 1`), `esp_lcd_panel_rgb.c` sets `lcd_ll_set_phase_cycles(dev, cmd=0, dummy=0, data=1)`,
       `lcd_ll_enable_output_always_on(dev, true)`, `lcd_ll_enable_rgb_yuv_convert(dev, false)`, latches via
       `dev->lcd_user.lcd_update = 1` (not S31's `lcd_update_reg`), and calls `lcd_ll_reset(dev)` + `lcd_ll_fifo_reset(dev)`
       before `lcd_ll_start(dev)` — there is **no dummy byte** injected at frame start in RGB mode on S3.
     - `LCD_LL_EVENT_UNDERRUN` does not exist on ESP32-S3 `LCD_CAM` (only `VSYNC_END` + `TRANS_DONE`); guard under
       `#ifdef LCD_LL_EVENT_UNDERRUN`.
     - Replace IDF 6.1's `esp_cache_get_line_size_by_addr()` with IDF 5.5's `esp_ptr_external_ram()` (`esp_memory_utils.h`)
       before calling `esp_cache_msync(..., ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED)`.
     - Ensure `XLE` (`GPIO 42`) retains `.flags.io_loop_back = 1` in `mcpwm_gpio_sync_src_config_t` when `LCD_H_SYNC`
       takes its output matrix slot.
3. **Latched `CONV_END` thermistor bug in `TPS65185` (`squid/src/power/tps65185.c:121-131`):**
   - `TMST_CONFIG.CONV_END` (`0x20`) latches high after a conversion and does not clear until a new cycle progresses;
     polling `control & CONV_END` immediately after writing `READ_THERM` (`0x80`) can exit on the first iteration and read
     stale `0 °C` (previously observed on T5S3 hardware in `LilyGoT5S3LgfxConfig.cpp:49`).
   - Waiting for `READ_THERM` to clear itself is not enough either: for a moment after the write the register still reads
     `0x20`, as after the last conversion. Polled at once, 6 of 23 cold starts returned `0 °C`, and the coldest tables
     then ran for the next 60 s.
   - **Fix:** Wait 2 ms, as whole ticks and one more, then until `!(control & SQUID_TPS65185_TEMPERATURE_START) && (control & SQUID_TPS65185_TEMPERATURE_CONVERSION_DONE)`.
     37 of 37 readings were right that way.
4. **Stray `phase_times` pointers in bundled `epdiy_ED047TC2.h` (`squid/third_party/epdiy_waveforms/src/epdiy_ED047TC2.h`):**
   - Auditing all 7 temperature ranges (`15..38 °C`) of `epdiy_ED047TC2` across mode 1 (`DU`, `16–22` phases) and mode 2
     (`GC16`, `38–57` phases) confirmed **zero undriven `(to != from)` pairs** in every range, and native 85 Hz framing.
   - However, two sub-tables (`epdiy_ED047TC2_mode_2_11_phases` and `epdiy_ED047TC2_mode_5_8_phases`) carry stray
     non-`NULL` `phase_times` pointers from an upstream manual edit, which SQUID rejects because hardware frame rate is
     fixed at 85 Hz (`11.76 ms/phase`).
   - **Fix:** Provide a dedicated `ed047tc2_tables.c` accessor (avoiding linking the other 8 `epdiy_*.h` panels' LUTs into
     flash) that copies the tiny `squid_waveform_t` metadata descriptors into static wrappers with `phase_times = NULL`
     while pointing directly at the `const` flash LUT byte arrays.
5. **LTO vs `IRAM_ATTR` ISRs (`scripts/lto.py`, `platformio.ini`):**
   - Witch Reader compiles libraries with `-flto=auto`. Cross-TU LTO inlining into `scan_lcd.c`'s `IRAM_ATTR` ISRs
     (`on_decision_point`, `lcd_interrupt_handler`) risks pulling flash-resident helpers into `.iram0.text` or breaking
     ISR placement.
   - **Fix:** Add `squid` to `custom_lto_exclude` in `platformio.ini` (alongside `NimBLE-Arduino` and `OtShaper`).
6. **Witch Reader `witchhunt` SDK surface vs upstream `Free-Ink/freeink-sdk#305`:**
   - Upstream `#305`'s `SquidDriver` omits several `PanelDriver` hooks that Witch Reader relies on:
     - `waveformRunning()` — required by `HalDisplay::waitRefreshOffBus()` (`lib/hal/HalDisplay.cpp:740-758`), because
       parallel panels have `pinBusy = -1`; without it, background tasks think an asynchronous refresh finished in `0 ms`.
     - Single-push text anti-aliasing (`supportsGrayFrame()`, `displayGrayFrameStart()`) and Dark Mode polarity hints
       (`invertsGrayFrame()`, `setBackgroundHint()`) — without these, every anti-aliased page falls back to `3` sequential
       refreshes (`1×` B/W + `2×` gray LSB/MSB passes).
     - `ED047TC2` AA tone mapping: light-mode text AA maps `(lsb, msb)` `(0,1) → 13` and `(1,0) → 7`, Dark Mode text AA
       (`backgroundIsBlack`) `moreInk = 12`, `lessInk = 5`.
     - 16-gray `grayLevels() = 16`, `borrowGray8Canvas()`, and `displayGray8Canvas()` for sleep covers and images, plus
       `witchhunt`'s 7-argument `displayGray16Image()` signature (`PanelDriver.h:436`).
     - **The net drive per code (`L = [0, 3, 3, 5, 6, 6, 7, 8, 9, 9, 9, 9, 12, 16, 19, 21]` at `24 °C`) is not a gray
       scale.** It balances the charge; codes that share a value end in different grays. Measured at 24 °C with a camera on
       2026-12-31, in % between black and white, codes `0..15` land at
       - 0, 1, 5, 8, 11, 20, 30, 39, 46, 53, 59, 63, 69, 73, 82, 100 as a picture of one code (`476×792`), and at
       - 2, 2, 5, 9, 12, 20, 29, 37, 47, 54, 61, 66, 72, 77, 88, 98 as 16 steps side by side on one page.

       What is around an area changes what the camera reads: an `80×100` patch of code 8 reads 52 on a white page and 41 on a
       black one. So name the layout with any list. An earlier list in this file, with code 8 at 37, was from before a
       picture was cleared first, and through black (item 11).
       The driver uses none of these values: it maps bytes to all 16 evenly, or at 24 to 26 °C by a table read from a
       dithered ramp (item 16). Inverting `L`, on top of $\gamma = 2.2$ and the reader's own `picture_tone` curve for the
       LovyanGFX driver, left a book picture only black and codes `11..15`.
       `HalDisplay::kGray8CanvasIsEven` now turns `picture_tone` off for SQUID, and picture pages take text AA bytes that
       are exactly codes 7 and 13 (`ReaderGrayCanvas::antiAliasingGrays()`).
     - `powerOffBetweenFrames()` / immediate `turnOff` rail drop (`HalDisplay.cpp:693-700`, Sunlight Fading Fix) and
       `refreshVcom()` / `wantsVcomReading()` wiring for NVS-persisted `squid_calibrate_vcom()` (`nvs/squid/vcom_mv`).
7. **ESP32-S3 `LCD_CAM` async FIFO underrun on direct PSRAM → AHB GDMA streaming (confirmed on T5S3 hardware):**
   - Unlike ESP32-S31 (`lcd_ll_enable_trans_buffer`), ESP32-S3's `LCD_CAM` has **no internal hardware `trans_buffer`** and
     **no `LCD_LL_EVENT_UNDERRUN` bit**, and `pioarduino`'s prebuilt `qio_opi` core uses
     `CONFIG_ESP32S3_DATA_CACHE_LINE_SIZE = 32`. On the first hardware flash, direct PSRAM → AHB GDMA streaming at
     `20 MHz` starved `LCD_CAM`'s 32-byte async FIFO under MSPI bus contention, silently shifting the horizontal byte
     stream by `128–256 px` mid-cycle inside `auto_next_frame` and scattering drive pulses across shifted columns.
   - **Fix (`squid/src/esp32/scan_feed_bounce.c`):** Stream through a **3-slot × 16-line internal-SRAM DMA bounce ring**
     (`3 × 3,840 B = 11.5 KB` zero-wait-state internal DMA SRAM, `access_ext_mem = false`, refilled via 32-bit word loops
     inside `IRAM_ATTR` `on_block_end`), while saving ~41 KB internal DMA RAM vs per-line GDMA descriptor lists. FIFO
     slips were not seen since.
   - **A late interrupt loses nothing or is reported (`squid/src/esp32/bounce_ring.h`).** The interrupt reads from the DMA
     which block ended last and refills all that are due. Once the DMA has read a block again before its refill, about 700 µs,
     nothing is driven any more: the rest of the stream holds, the update fails and is repaired with a `CLEAR`. Counted on a
     data pin with the interrupts of that core held off, 60 streams each: 500 µs broke none, 800 µs broke 32, 1.1 ms all 60,
     and every broken one was reported. In normal use the longest gap seen is 395 µs, one block being 346 µs.
   - **The DMA reads a list item about a block before the rows it points at.** Until 2026-12-30 each refill wrote the length of
     its item, because the last block of a frame was shorter. A refill about a block late was then played with the old length,
     and the image moved by two lines for the rest of the update, unreported. All blocks now have 16 lines and go on from one
     frame into the next, and the items never change while the DMA runs.
   - **The LCD starts in the same critical section that takes the start time.** Half a millisecond between the two made the first
     refill look a round late. And a refill still running when the next stream is set up is waited for.
   - **That interrupt runs while a flash write has the cache off**, so it may read PSRAM and flash only when they stay
     readable until it returns. It asks whether the scheduler is suspended on its core: ESP-IDF suspends it on both cores
     before it touches the cache. Slots it could not read hold, and the frame is scanned again for them
     (`squid/src/esp32/frame_pass.h`, `repeated=` in the update line). Without this a sector erase during a page turn hung
     the board until the watchdog reset it. With it, 59 refreshes interrupted by erases or short writes from either core
     went through. Text comes out the same; dark and middle grays get 12–16 % lighter after 80–90 extra passes, as they do
     with hold frames of any kind.
8. **Xtensa LX7 PIE SIMD kernels, lazy margin zeroing & `HalPowerManager` idle downclocking:**
   - Initial upstream `2d2e9f859` targeted RISC-V `Xespv 2.2` (`__riscv_xespv`), while rebasing onto `83837aa31`
     brought native 128-bit Xtensa LX7 PIE SIMD assembly (`build_transitions_s3.S` + `render_transitions_s3.S`), backed
     up by `-O3` word-batched scalar edge handling in `render_fast.c` and gated `transition_buffer` allocation
     (`squid_vector_kernel_available()`).
   - Combined with lazy clean-margin zeroing in `engine.c` (replacing upfront `389 KB` `clear_dirty_frame_rows`
     PSRAM `memset`), trimming redundant trailing `0 V` hold phases before `SQUID_ENGINE_DISCHARGE_FRAMES`, non-flashing
     `SQUID_REFRESH_CLEAN` (`GL16`) for light-mode `HALF_REFRESH`, fused single-pass 32-bit
     `composeBwAndGrayToSquid4Bit()`, unlocked async overlap on pre-rendered single-push AA turns
     (`EpubReaderActivity::renderBufferDisplayPass`), and keeping the CPU at `240 MHz` in
     `HalPowerManager::mayLowerClock()` during async SQUID scans, `late` stays at `0` on text with full loop-task overlap.
     Light-mode `HALF_REFRESH` has since gone to `FULL(GC16)` (section 2.4).
9. **Pictures are rendered from one image (`render_pixel_pairs_s3.S`, `find_pair_image()` in `engine.c`):**
   - *Measured:* a whole frame through the transition buffer takes 14.1 ms on an idle board and up to 18.7 ms during a
     refresh, against 11.78 ms a frame. Only 3.3 ms are lookups; the rest is PSRAM, 8.5 ms for reading the 518 KB alone.
     A picture that uses all 16 codes leaves no phases to merge, so 8–11 empty frames slipped into each.
   - `CLEAR` goes to one level and then starts from one level, so the other image alone gives each transition. Its 4-bit
     rows are half the bytes: 8.4 ms idle, 11.8 ms at most during a refresh, `late = 0`, for 2 KB of internal RAM.
   - *Tried and dropped:* copying bands of the transition buffer to internal RAM by DMA (`squid_dma_copier`). It gained a
     tenth, late frames went from 8–12 to 5–9, and it cost 23 KB of internal RAM. Cache preload gained up to a tenth, autoload less.
10. **A refresh that fails is tried again, then reported:** `set_output_enable` returns its I2C result; an update that got
    part of its waveform out makes the next one a `CLEAR`; the worker tries once more and then
    `SquidDriver::displayCommitted()` is false, which `HalDisplay` logs at the next display call. A display that could not
    be created at boot is tried again at every refresh. Provoked with a refused output enable, once and twice in a row.
    The same goes for the smaller things: a failed temperature read keeps the last value (25 °C before the first) and is
    tried again after 5 s, a worker task that could not be created is tried again at the next refresh, a VCOM that could
    not be saved is logged, and `BoardT5S3::begin()` cuts the panel's supply, which a crash can leave on. The first two were
    provoked on the board. `squid/test/test_display.c` covers the display object.
11. **A `CLEAR` goes through black, not white, where the image on the panel is known.** What a pixel showed before leaves
    less of a trace that way. Measured at 24 °C as the difference a text page before makes, in % of black to white, over
    the grays of a page:

    | Page | no clear | through white | through black |
    |---|---|---|---|
    | 2-bit XTC, gray areas | −1.37 to +0.40 | −1.04 to −0.30 | −0.18 to +0.15 |
    | Book picture | — | −1.23 to −0.38 | −0.38 to +0.02 |

    It takes 3 frames more. After a scan that broke off (`needs_clear`) the image is not known, and the `CLEAR` goes through
    white. The app asks `HalDisplay::picturesWantFullRefresh()` and sends pages with a dithered picture or a large gray
    area as `FULL_REFRESH`, which is this `CLEAR`. In Dark Mode the page before used to show in a picture with 4.4–8.5 %;
    now at most 0.1 %.
12. **What is erased leaves a trace in the background around it.** A driven pixel also moves the background next to it a
    little: on black it gets lighter, on white darker. No waveform drives black on black or white on white, so it stayed: as
    the outline of old text, and as a gray patch where a dithered gray had been (the buttons of the light drawer, one black
    dot in four pixels). `PARTIAL` and `DU` now give the background within 2 px of an erased pixel the end of the drive an
    erased pixel gets, on both backgrounds (`EDGE_SHARE_*` in `engine.c`: on black a third of that drive's net frames,
    in `DU` a seventh; on white a quarter and an eighth). The same goes for the background next to a new
    single dot (background left and right of it), or old text stays visible in a dithered gray drawn over it. At 24 °C, in
    % of black to white:

    | | without | with |
    |---|---|---|
    | page under the drawer's buttons, 1 / 3 / 6 visits, light | −4.5 / −7.0 / −8.7 | +0.3 / +0.3 / −0.3 |
    | old text / its outline after 11 light turns, anti-aliased (without: 3 runs) | −2.5 to −4.3 / −1.0 to −1.6 | −1.5 / +0.1 |
    | the same, not anti-aliased | −2.1 / −1.0 | −1.4 / +2.4 |
    | old text / its outline after 11 Dark Mode turns, anti-aliased | +2.1 / +1.8 | 0.0 / 0.0 |
    | the same, not anti-aliased | +1.8 / +1.4 | +0.5 / +0.6 |
    | light turn, anti-aliased / not | 502 / 326 ms | 524 / 348 ms |

    Taking every new pixel for a dot made new text up to 3 % lighter; with single dots only it stays as dark as it was
    (strokes 86.1 against 86.3 %). A larger share in `DU` made the outline of Dark Mode darker than the background from the
    first turn. On balance, because black → white in `GC16` starts with six frames toward black from 18 to 24 °C.
    This drive goes one way only, so the panel rests at 0 V for half a second once the page is shown
    (`squid_display_rest()`; the rails stay up for 30 s anyway). The next refresh ends the rest. After ten refreshes without a
    whole one the edges are left alone until there is one, so quick page turns show old text again. Section 8 has the
    measurements. `squid/test/test_erased_edges.c` checks every pixel against the rule.

13. **The scan waited for three finished frames, and the rails for the refresh:**
    - *Before:* the stream started when all three frame buffers were full, 40 ms of rendering. After 30 s without a refresh
      the rails were down, and the refresh brought them up itself (26 ms).
    - **Fix:** `squid_scan_can_start()` (`squid/src/core/scan_start.h`) goes through the frames of the plan after each finished one
      and starts the scan as soon as every later frame is ready in time, or no later than after a start with full buffers.
      It takes 1.5 times the time a frame took before the scan, because both read PSRAM (measured: 1.2 to 1.4 times).
      `squid/test/test_scan_start.c` checks this against every temperature range, random transitions and render times.
    - **Fix:** `SquidDriver::beginPowerOn()` has the worker bring the rails up, and read the temperature when that is due,
      while the page is still being drawn. The EPUB and XTC readers call it at the press.
    - *Measured at 24 °C, before → after, with the same late frames:*

    | | frames ready at the start | refresh |
    |---|---|---|
    | anti-aliased turn | 3 → 1 | 537 → 511 ms |
    | the same after 33 s of reading | 3 → 1 | 560 → 510 ms |
    | Dark Mode turn, anti-aliased | 3 → 2 | 552 → 540 ms |
    | Dark Mode turn, no anti-aliasing | 3 → 1 | 398 → 385 ms |
    | forced refresh | 3 → 2 | 549 → 534 ms |
    | picture | 3 → 2, both passes | 1,059 → 1,033 ms |
    | text straight after a picture | 3 | 667 → 668 ms (11 late frames) |
    | menu step (`DU`) | 1 | 349 → 348 ms |

    - What is left of the page before did not change (Dark Mode text, Dark Mode pictures, gray XTC areas).

14. **A dark ring in smooth shading came from the `GC16` table for 24 to 27 °C:**
    - *Symptom:* a shaded ball had a dark ring near its edge that is not in the picture, a gradient a dark band, both at the
      tones between codes 4 and 6.
    - *Cause:* the driver makes the tones between two codes by mixing pixels of both. In this table the pushes from black to
      code 5 end 3 to 6 frames before those to codes 4 and 6, so neighbouring pixels are pushed in opposite directions for 10
      and 8 frames, and the mix comes out darker than it should.
    - **Fix:** `ed047tc2_tables.c` uses black → code 5 of that one table 4 frames later, in a copy in RAM (2.4 KB). The vendored
      file is unchanged, and so are the pushes and their balance. Text updates start every transition at once and are not
      affected. `squid/test/test_ed047tc2_tables.c` compares every other entry with the vendored tables.
    - *Measured at 24 °C,* 1:1 mix of two codes against the mean of the two, in % of black to white:

    | Codes | before | now |
    |---|---|---|
    | 4 and 5 | −5.7 | −2.5 |
    | 5 and 6 | −8.7 | −1.1 |
    | 8 and 9 | −5.0 | −5.0 |
    | 14 and 15 | +2.9 | +2.8 |
    | all others | −3.3 to −0.1 | −3.3 to −0.2 |

    - A picture that uses code 5 takes 1,021–1,023 ms instead of 1,031–1,034: nothing is pushed in the first frame any more.
    - Open: section 8, "Smaller".

15. **The comparison before each refresh went over the whole panel, whatever had changed:**
    - *Before:* `analyze_rows()` wrote the transition of every pixel into the 518 KB buffer in PSRAM, and the whole image was
      copied into the glass state at the end. A menu step in portrait is short but touches 483 of the 540 panel rows.
    - **Fix:** each row is compared from both ends, and only what is between the first and the last changed group is written
      and copied. The edges of erased text (item 12) are searched 32 pixels at a time, only where a row changed, and the
      transitions of a row are collected four pixels at a time.
    - *Trap:* Arduino compiles for the ESP32-S3 with `-fno-builtin-memcpy`, so a 4-byte `memcpy()` is a function call. The first
      version was slower than the old code for that reason (61 ms instead of 42). The inner loops call `__builtin_memcpy()`.
      Our builds dropped the flag on 2026-12-30 (#1481); the SDK keeps the calls for other projects.
    - *Measured at 24 °C,* comparison / whole refresh in ms, medians, `late = 0` before and after:

    | | before | now |
    |---|---|---|
    | menu step | 53.8 / 349 | 16.5 / 300 |
    | step on Home | 50.5 / 347 | 18.8 / 307 |
    | anti-aliased turn | 41.8 / 510 | 34.4 / 502 |
    | Dark Mode menu step | 61.8 / 345 | 19.4 / 292 |
    | Dark Mode turn, anti-aliased | 88.2 / 535 | 55.1 / 502 |
    | Dark Mode turn, no anti-aliasing | 88.0 / 380 | 54.9 / 346 |
    | forced refresh | 38.6 / 534 | 37.4 / 534 |
    | picture | 38.7 / 1,022 | 37.4 / 1,019 |

    - `squid/test/test_changes_only.c` and `test_erased_edges.c` check it against the rule pixel by pixel. The host has no vector
      kernel, so a lab build did the same on the board: 131 updates in light and Dark Mode, none wrong. What is left of old
      text in Dark Mode is the same as before.

16. **Smooth shading in pictures kept faint rings with every waveform fix in:**
    - *Cause:* bytes were spread evenly over codes that do not lie evenly. In a dithered ramp at 24 °C, codes `0..15` come
      out at 1.7, 1.5, 5, 9, 12, 20, 29, 37, 47, 54, 61, 66, 72, 77, 88 and 98 % between black and white, and most mixes of
      two codes are not as bright as the average of the two.
    - **Fix:** `SquidTone.h` holds a table of 256 positions between the codes, read from four photos of the ramp the old mapping
      drew. Each gray gets the mix that lands on a smooth curve through the old tones. The bytes of text and its anti-aliasing
      (0, 119, 221, 255) stay on their codes.
    - *Only at 24 to 26 °C:* other temperatures use other waveform tables with other grays, and none of those is measured. There
      the mapping stays even. `displayGray8Canvas()` powers the panel up before it dithers, so it knows the temperature the
      refresh will be driven for.
    - *Measured at 24 °C* with the table in the driver, both mappings in one session, two photos each: steps left in smooth
      shading 0.83 and 0.85 before, 0.38 and 0.41 now on a ramp (L* rms), 0.78 and 0.82 before, 0.63 now on three shaded balls.
      A picture takes 1,021 ms with either, `late = 0`. Text beside a picture looks the same as on a page without one.
    - *Trap:* a table made from photos of 16 plain pages did not work. A code reads up to 6 points differently in a ramp than on
      a page of its own, and a white patch 99 % on a white page but 77 % on a black one.
    - *Error diffusion* (Floyd-Steinberg) left the same steps as the even mapping, and cannot be corrected this way: a gray has no
      fixed pattern there.

---

## 4. Integration architecture and A/B rollback plan

1. **Compile-time switch (`FREEINK_USE_SQUID`):**
   - Default `FREEINK_USE_SQUID=1` on `FREEINK_DEVICE_LILYGO` selects `DisplayController::Squid` + `SquidDriver` and drops
     `M5GFX` from `[lilygo_board]` `lib_deps`.
   - Keep a companion `[env:lilygo_t5s3_lgfx]` build environment in `platformio.ini` passing `-DFREEINK_USE_SQUID=0` with
     `M5GFX@^0.2.19` so both drivers can be flashed back-to-back on the same T5S3 unit for camera and timing A/B tests,
     and so an immediate zero-risk fallback exists during hardware validation.
2. **Thread-safe `PCA9535` + `TPS65185` access (`BoardT5S3`):**
   - Add `BoardT5S3::writePca9535Port1Bits(uint8_t mask, uint8_t levels)` acquiring `BoardT5S3::ScopedI2CLock` around the
     read-modify-write of the output register (read over I2C each time, no shadow copy), and wrap all SQUID `i2c_read`/`i2c_write` callbacks (`TPS65185 @ 0x68`) in
     `BoardT5S3::ScopedI2CLock` so background touch (`GT911`) or RTC (`PCF8563`) polls on Wire (`GPIO 39/40`) cannot race
     with SQUID's render worker task.
3. **Single-push AA and fast B/W path inside `SquidDriver`:**
   - Pure 1-bit `display()` (`FAST_REFRESH` / `HALF_REFRESH` / `FULL_REFRESH`): expand 1-bit packed plane into SQUID's
     4-bpp `front` buffer (`0x0` black, `0xF` white) and run `SQUID_WAVEFORM_DU` (`FAST_REFRESH`) or
     `SQUID_WAVEFORM_GC16` (`HALF_REFRESH` / `FULL_REFRESH`, with `SQUID_UPDATE_CLEAR` on `FULL_REFRESH` so full screen
     cleans scrub unaddressed background charge).
   - Anti-aliased page turns (`displayGrayFrameStart` → `displayGrayFrame`): stash the 1-bit B/W plane on
     `displayGrayFrameStart()` without driving the glass, then combine `(bw, lsb, msb)` in a single pass into 4-bpp
     tones and run one `SQUID_WAVEFORM_GC16` update (`~450–520 ms` projected total vs `~1.48 s + gray` or `~2.7 s` today).

---

## 5. SQUID upstream and our copy

SQUID's author asked for our changes as separate PRs ([`Tcenova/squid#1`](https://github.com/Tcenova/squid/issues/1)). They
are branches of [`jpirnay/squid`](https://github.com/jpirnay/squid), made from squid's `main` of 2026-12-30 (`add6a79`). The
fixes are merged ([`#2`](https://github.com/Tcenova/squid/pull/2)), the ESP32-S3 backend is open
([`#3`](https://github.com/Tcenova/squid/pull/3)). The others have to be rebased before they are offered:

| Branch | What | Here |
|---|---|---|
| `fix/any-chip` | thermistor, output enable and `CLEAR` after a broken scan, last good temperature, GPL-3.0 text, no flash code in the scan interrupt | section 3 items 3 and 10 |
| `feat/esp32s3-scan` | the ESP32-S3 scan backend, on ESP-IDF 6.1.1 and 5.5 | section 3 items 1, 2 and 7 |
| `feat/render-from-one-image` | pictures from one 4-bit image, margins zeroed once per buffer | section 3 items 8 and 9 |
| `feat/power-on-ahead` | `squid_display_power_on()` | section 3 item 13 |
| `feat/early-scan-start` | the scan starts as soon as rendering keeps ahead of it | section 3 item 13 |

The branch `witchhunt` is all of them together plus one commit of our own, and `freeink-sdk/libs/display/squid/` is a copy of
it. That commit holds what upstream did not want as it is, or wants to talk about first:

- **No holds at the end of a table.** On the author's panel, black turned light gray without them. At 24 °C it saves one frame
  of an anti-aliased turn and three of a black and white one (calculated).
- **`CLEAR` through black** (section 3 item 11): measured on this panel only.
- **The driven edges of what is erased, and of single dots** (item 12), with the panel's rest after them: see section 8. A
  general form of it, where the board gives the numbers, is proposed in `Tcenova/squid#1` (branch `proposal/panel-care`).
- **The `ED047TC2` tables** with code 5 four frames later (item 14), and without the stray `phase_times` (item 4).
- **The shorter comparison** (item 15) and the statistics behind the `timing:` line. Not offered yet.

When a branch is merged upstream, `witchhunt` becomes the new `main` plus that commit. Two rules for a change: in the squid
branch first, never only in the copy; and upstream builds with ESP-IDF 6.1.1, while our firmware is on 5.5.5.

---

## 6. Remaining unexploited opportunities (handoff roadmap for next agent)

The refresh of an anti-aliased turn takes 502 ms, 436 ms of it waveform and about 34 ms the comparison with the page
before. Items 3, 6, 7 and 9 are done (section 3 items 13 and 15); item 10 comes next, then 1. Gains marked *estimated* have not been
measured.

1. **Text straight after a picture:** a `FULL` from many levels to a text page still renders through the transition buffer
   and gets about 12 late frames (`690 ms` instead of `550 ms`). Black and white text does not show it. Rendering two phases in
   one pass over the buffer would halve the reads, for a fourth frame buffer and 5 KB more of internal RAM; not tried.
   On the way to a picture the wait is elsewhere: the panel starts 0.77–0.87 s after the press, against 0.25 s for a
   text page, since pictures are not pre-rendered.
2. **True sub-rectangle window refreshes (`displayWindow` & `displayGrayscaleWindow` via `squid_rect_t`):**
   - The speed reason is mostly gone: a menu step is compared in 16.5 ms (section 3 item 15), of which reading both images
     alone takes 8.5 ms. What is left is the gray around the window.
   - *Opportunity:* `squid_engine_update()` already accepts `const squid_rect_t* area` (`8-pixel` horizontal alignment)
     and holds all pixels outside `area` at `0 V` — preserving **existing 16-level grayscale images** outside the
     rectangle! Adding `squid_display_update_area(..., const squid_rect_t* area, ...)` in `squid/src/display.c` and
     implementing `SquidDriver::displayWindow()`, `canUpdateGrayscaleWindow()`, and `displayGrayscaleWindow()` in
     `SquidDriver.{h,cpp}` will allow popups / dictionary cards / frontlight overlays to paint without disturbing 16-gray
     illustrations elsewhere on the page.
3. **Done: rails up at the press** (section 3 item 13).
4. **Dedicated fast 4-tone text-AA waveform (`24–28` phases for text-only `PARTIAL`):**
   - *Measured bottleneck:* `PARTIAL(GC16)` scans `36–44` frames (`435–518 ms` raw scan time depending on temperature)
     because `ED047TC2`'s general `GC16` table covers all 256 `(0..15 -> 0..15)` transitions.
   - *Opportunity:* Plain text pages only ever use 4 levels (`{0, 7, 13, 15}` in light mode, `{0, 5, 12, 15}` in Dark
     Mode). A compact 4-tone 85 Hz table (`~24–28` phases, falling back to `GC16` automatically whenever
     `transitions_reach_targets()` sees any other gray nibble from a prior image page!) could bring single-push AA text
     turns from `~618 ms` down to **`~390–440 ms`**.
5. **Calibrated 4-level fallback reflectance (`SquidDriver::imageGrayLevels()`):**
   - Override `PanelDriver::imageGrayLevels(uint8_t levels[4])` with the codes the four levels go out as (`0`, `7`, `13`,
     `15`, so `0 / 119 / 221 / 255`), so any path that still quantizes to 4 levels places its thresholds there rather than
     at even `0 / 85 / 170 / 255` spacing.
6. **Done: the engine's statistics are logged.** The `[squid] timing:` line after each refresh gives the time to the first
   scanned frame and its parts, how many frames were ready (`started after`), the waits, the shortest and longest frame and
   the worker's free stack (1,052 of 4,096 bytes at the least so far).
7. **Done: the scan starts with fewer than three finished frames** where the plan allows it (section 3 item 13).
8. **Render the next page while the waveform runs** (*estimated* 75–120 ms, only for turns in quick succession).
9. **Done: a cheaper search for the edges of erased text** (section 3 item 15). It still adds about 20 ms to a Dark Mode turn.
10. **Work beside the scan instead of before or after it** (*estimated*): copying the glass state while the last frames are
    scanned, 10 ms a turn (it changes what holds after a scan that broke off); not writing the transition buffer in the two
    passes of a `CLEAR`, which render from one image (item 9 of section 3), up to 40 ms a picture; a table for composing
    anti-aliased pages, 8 ms a turn.

Looked at and not worth it: a higher pixel clock (the waveforms are made for 85 Hz), scanning part of the height, another
gray code, and breaking an update off for the next one.

---

## 7. On-device validation checklist

- [x] **Boot & `scan_lcd` stream bring-up:** Confirmed on the T5S3 (`pclk = 20,000,000 Hz`,
  `frame_avg = 11,776 µs`, `84.92 Hz`, `late = 0`, zero dummy-byte shift in RGB mode).
- [x] **Internal-SRAM DMA bounce ring under concurrent SD reads and mapped flash reads:** Verified across boot `CLEAR`, `Home` cover
  loads, Background-C incremental CSS layout, and consecutive pre-rendered book page turns (`late = 0`, crisp alignment).
- [x] **Flash writes and erases during a refresh:** from a test task on either core (section 3 item 7). 79 refreshes under such writes on the
  current build: 57 interrupted, none failed.
- [x] **Firmware updates with their progress screens (2026-12-30):** from the card in 73 s with 79 progress refreshes, none
  late or repeated; online from GitHub in 68 s with 50 refreshes, of which 44 scanned frames again because of the flash
  writes (211 frames). No refresh failed, no pixel was driven wrongly, the bar was readable on every photo, the flash held
  the image byte for byte, and the board restarted into it.
- [x] **VCOM auto-calibration & NVS persistence:** Calibrated `-1610 mV` via `TPS65185` `ACQ` kick-back on first boot,
  persisted to `nvs/squid/vcom_mv`, and reloaded on warm reboot.
- [x] **Baseline & PIE SIMD refresh latency smoke test (`tools/devctl.py`):** Verified `squid` `83837aa` ESP32-S3
  Xtensa LX7 PIE SIMD assembly kernels (`build_transitions_s3.S`, `render_transitions_s3.S`) on silicon, text with
  `late = 0` even under concurrent Background-C HTML/CSS layout. Times at 24 °C: section 2.3.
- [x] **16-gray pictures in a book:** 16-step chart, ramp, shaded scene and a real cover, photographed on the stand. With
      the `CLEAR`, a picture after a dense text page and after a white one differ no more than two photos of one screen do.
- [x] **Sleep cover & text on a picture page:** a sleep cover shows its own grays. The same paragraphs on a page with a
      picture and on one without differ by about 1 % of paper white, so the AA grays match.
- [x] **2-bit XTC:** all four levels are told apart, text pages turn cleanly, and large gray areas no longer show the text
      of the page before (section 3 item 11). In Dark Mode both grays come out white: the reader sends no gray planes
      there, on any board.
- [x] **Dark Mode:** menu, page turns with and without anti-aliasing, a forced refresh, pictures and 2-bit XTC, with the
      numbers of section 3 items 11 and 12. Pictures are drawn as dithered black and white
      (`ReaderImageMode::forOutput()`). Of 300 turns in a row 5 had late frames, as many as before those changes.
- [x] **Light drawer (2026-12-30):** every button over Home, a text page, a picture and an XTC page, in light and Dark Mode
      and all four orientations, and its sleep button. It opens in about 0.3 s and closes in 0.3 to 0.5 s. Dragging along the bar
      cannot be done over the serial port and was not tested. What its buttons left on the page: section 3 item 12.
      With that fixed, a lab build checked 186 updates against the plain rule (the drawer, pictures, XTC, quick page turns and
      menu steps, light and Dark Mode), none wrong. The board also slept and woke from the drawer and right after a turn,
      while the panel still rested.
- [ ] **Extended reading-session soak & ghosting A/B (`lilygo_t5s3` vs `lilygo_t5s3_lgfx`):** Compare text stem weight,
  light-mode & Dark Mode AA fringes, and residual ghosting over 25+ consecutive page turns.
- [ ] **Thermistor temperature bands (`15..38 °C`):** Verify waveform transitions across cool/warm ambient temperatures, and
  look for dark rings in shaded pictures there (section 3 item 14).
- [x] **The table for pictures (2026-12-31):** ramp, shaded balls and a page with text above and below a picture, with the
      numbers of section 3 item 16.
- [ ] **The same table for other temperatures:** one for 21 to 24 °C and one for 27 to 30 °C.
- [x] **Deep sleep and wake (2026-12-30):** ten times, from Home, a text page, a picture page, a Dark Mode page and right
  after a page turn. The board slept 2 to 5 s after the command, with all supply and output lines of the panel off (port
  chip read at the wake, before anything wrote to it), and was ready 2.3 to 3.2 s after the wake, on the same page. The
  picture did not change in 25 s of sleep (0.4 %, as between two photos of one screen), and nothing of it was left after the
  wake. A timer woke the board, not the power button. The board never sleeps lightly: its touch chip cannot wake it.
- [ ] **Power rails & deep-sleep current:** Verify the 30 s rail-hold auto-shutdown and the deep-sleep current on battery.
  (`Sunlight Fading Fix`, which cuts the rails after every refresh, is not offered on this board.)
- [x] **SDK pin:** `jpirnay/freeink-sdk#77`, `#78` (the rest after driven edges) and `#79` (light pages and single dots,
  section 3 item 12) are merged into `witchhunt`; the pin is that merge, `906099fa`.

---

## 8. Open findings from the 2026-12-29 review

From reading the code unless a measurement is given. In the order they should be settled before the firmware PR leaves draft:

1. **Pre-rendered turns changed for every board.** `displayPreRenderedPage()` and `renderBufferDisplayPass()` in
   `EpubReaderActivity.cpp` are not limited to SQUID; no run on another board is recorded.
2. **Driving the edges goes one way only (section 3 item 12).** Dark Mode, measured 2026-12-30 at 24 °C with
   anti-aliasing, in % of black to white after 11 Dark Mode turns, where the old text was and in its outline:

   | Frames toward white, then toward black | text | outline |
   |---|---|---|
   | none | +2.4 | +2.3 |
   | 0, 7 (in use) | −0.1 / −0.2 | +0.5 / +0.3 |
   | 0, 3 / 0, 4 / 0, 5 | +0.8 / +0.5 / +0.4 | +1.6 / +1.4 / +1.3 |
   | 3, 3 / 5, 5 | +3.4 / +1.7 | +9.6 / +6.6 |
   | 7, 7 / 10, 10 | +0.9 / +0.2 | +4.6 / +2.8 |

   So equal frames both ways leave more outline than none at all, and fewer frames leave more than the seven in use. The
   panel therefore rests at 0 V for half a second after such a page. After 200 turns between the same two pages, then light
   mode and two forced refreshes, the edges differed from the paper around them by +0.33 to +0.60 % without the rest and by
   −0.29 to +0.25 % with it (4 runs each); without darkened edges by −0.70 % (1 run). None of it can be seen. Not known:
   what thousands of turns do, and whether ten refreshes without a rest is a good limit.
   Light pages, 200 turns, then two forced refreshes: the edges came out 0.55 and 0.52 % darker than the paper around them
   with 7 frames, 0.36 % with the 5 in use. In the runs without the drive in between they went back by 0.47 and 0.51 %.
   `EDGE_SHARE_GC16` and `EDGE_SHARE_DU` in `engine.c` set the drive, `REST_FRAMES` and `UPDATES_WITHOUT_REST_MAX` in
   `display.c` the rest.

Settled since the review: the previous screen in light-mode pictures and sleep covers (`CLEAR`), late or lost scan
interrupts (section 3 item 7), failures that did not reach the app (item 10), late frames in pictures (item 9), the page
before in 2-bit XTC pages and in Dark Mode (items 11 and 12), and the first refresh after a start: after a restart from a
sleep cover, Home showed no trace of the cover on its white areas (under 0.7 of 180 camera levels), nor after a real deep
sleep (section 7).

The licence is settled too. The `ED047TC2` tables (29 KB in the image) come from `epdiy` and are LGPL-3.0, which
`freeink-sdk/NOTICE`, the `PROVENANCE.md` beside them and `CREDITS.md` now say. The firmware as a whole is under GPL-3.0 on
every board already, because of wolfSSL, and the LGPL-3.0 allows that. Tables of our own, measured on the stand, would
take about two weeks and change nothing about that.

Smaller:

- The worker task has no fixed core and 4 KB of stack, of which the I2C error path leaves a few hundred bytes.
- In the 33–38 °C band the `DU` table does not balance the charge of `GC16`; the other bands do.
- `setOverlayFullTone` is ignored, though the XTC path uses it.
- In Dark Mode, white text that stays white from page to page gets up to 5 % darker until the next `HALF`; without darkened
  edges it was 2 %.
- The same on light pages: black text that stays in place gets about 6 % lighter in 11 turns, with and without driven edges.
- The driven edges of light pages are measured with the 24 to 27 °C table only. With the table for 21 to 24 °C on the same
  24 °C panel, the page under the drawer's buttons came out +2.6 / +2.4 / +1.8 % after 1, 3 and 6 visits, against
  −2.9 / −5.6 / −7.4 % without the drive. To be measured in a cooler room.
- The page after one with a picture in Dark Mode or with a gray XTC area keeps 1.1–1.5 % of it, although it goes out as a
  `FULL` (measured).
- Mixes of codes 8 and 9 come out 5 % of black to white too dark at 24 °C (section 3 item 14). Code 9 one frame later mends
  that (−1.6) and moves the error to codes 9 and 10 (−4.3). In pictures the table of section 3 item 16 makes up for it.
- The tables for other temperatures have codes that are out of step too, so rings at other tones are to be expected there.
  Calculated, not seen, 5 or more opposed frames: 15–18 °C 3/4, 6/7, 8/9 and 9/10; 18–21 °C 1/2, 5/6 and 8/9; 21–24 °C 8/9
  only; 27–30 °C 1/2, 2/3, 9/10, 12/13 and 13/14; 30–33 °C 1/2, 3/4, 4/5 and 9/10; from 33 °C 1/2, 2/3, 3/4, 4/5, 6/7, 8/9,
  11/12 and 13/14. (0/1 and 14/15 have them in most tables, and at 24 °C no dark mix.) Each delay has to be measured at its
  temperature: one set for 24 °C, calculated from the opposed frames alone, did worse on codes 4 and 5 than the delay in use.
- Unexplained: there are spells of some minutes in which the grays of the gray XTC page come out differently from turn to
  turn, always too dark, with black and white as always. Seen twice, 2026-12-29 23:54 to 00:18 (6 of 28 photos, by up to 13 %
  of black to white) and 2026-12-30 12:16 to 12:27 (dark gray 0.22–0.36 of the gray card beside the device). Outside the
  spells it is 0.39–0.44, and falls evenly by about 0.03 over the first turns. In both spells the log lines were those of a
  good turn. In the second one the board sent the same frames every time (checksum), the build from before the merge with
  master did it too, and the temperature reading was the usual 24 °C.
  - Tried outside a spell, 2026-12-30 13:54 to 14:13, none of it had an effect: the front light at 100 % during the refresh
    only, about 18 times the light of the room on the ink (0.414 with and without, 4 and 5 turns); the battery charging at
    300 to 350 mA, not charging, or feeding the board alone (0.417, 0.413, 0.410); Dark Mode screens just before (0.410).
  - During the second spell the front light seemed to darken the gray by 12 %. That did not repeat.
  - Not ruled out: daylight, 1.4 to 2 times the lamp's light in the second spell but absent in the first.
  - LovyanGFX was steady too in that hour (0.181–0.187, no effect of the front light, 5 turns). Whether it has such spells is
    open: it has to be on the board during one.
  - Seen a third time, on 2026-12-31 at 09:18, for one page: a picture of code 6 alone (`CLEAR`, 24 °C) came out at 10 %
    instead of 30 %, with the pages before and after it as usual. Its log line was that of a good update again (no late or
    repeated frame, no late refill, no power fault). Against a page of code 4 the error grew evenly over the panel lines, by
    4 % from the first to the last, without a step. A picture mixed up or a frame lost as a whole would not do that. It did
    not come back in 88 showings of code 6 (29.5 to 31.0 %) and 88 of code 5 between 09:33 and 09:57, 12 of them of pages
    prepared just before, as that one was.
- `[env:lilygo_t5s3_lgfx]` is not built by CI.
