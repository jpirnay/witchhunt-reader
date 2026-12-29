# LilyGo T5S3: SQUID raw-parallel display driver

Status: ESP32-S3 prototype implemented (`jpirnay/freeink-sdk#77`) and smoke-tested on physical LilyGo T5-4.7-S3 Pro
(`960×540` `ED047TC2`, serial `DC:B4:D9:2B:EE:D4`) as of 2026-12-28; in draft while extended reading-session soak,
temperature-band, and sleep/power tests run. Current shipping stack reference:
[../lilygo-t5s3-display-stack.md](../lilygo-t5s3-display-stack.md).

Upstream references:
- [`Free-Ink/freeink-sdk#305`](https://github.com/Free-Ink/freeink-sdk/pull/305) — introduces `DisplayController::Squid`
  and `SquidDriver` for the Metalio E-Ink 4 Plus (`1216×684` raw parallel panel on ESP32-S31, ESP-IDF 6.1).
- [`Tcenova/squid`](https://github.com/Tcenova/squid) (`83837aa31`) — standalone C11 raw-parallel e-paper scan engine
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
     every line (`22.25 µs` period = `445` `PCLK` ticks = `95` front porch + `240` active + `110` back porch).
   - `XLE` (`GPIO 42`) is routed back through the ESP32 GPIO matrix into `mcpwm_new_gpio_sync_src`, resetting the
     `MCPWM` counter to `0` on every `XLE` rising edge with zero software jitter. Outside scans `CKV` is disconnected
     from `MCPWM` and held high (`GPIO_LEVEL_HIGH`).
3. **Circular `GDMA` descriptor loop direct from PSRAM:**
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

| Metric | Previous T5S3 (`LgfxEpdDriver` + `M5GFX`) | SQUID on Metalio (`1216×684`, `freeink-sdk#305`) | SQUID on T5S3 (`960×540` `ED047TC2`, measured on `DC:B4:D9:2B:EE:D4`) |
|---|---|---|---|
| Frame scan period | `33.1–46.7 ms` (`21–30 Hz`) | `11.77 ms` (`85 Hz`) | **`11.776 ms` (`84.92 Hz` @ `20 MHz` `PCLK`)** |
| Boot two-pass `CLEAR` (`W + GC16`) | — | — | **`1,170 ms`** (`11 / 80` frames, `ana = 38 ms`, `rnd = 70 ms`, `late = 0`) |
| Fast B/W (`DU`) | — | `483 ms` | **`375–384 ms`** (`2 / 26` frames, `pwr = 4–5 ms`, `late = 0`) |
| Single-push AA page turn | `1,170–1,480 ms` (`31` frames) | — | **`618–620 ms`** (`PARTIAL(GC16)`, `16 / 44` frames, `late = 0`, unlocked async overlap) |
| Non-flashing `CLEAN(GL16)` (`HALF`) | `2,640–3,137 ms` (`63` frames + `187 ms` re-tag) | `1,150 ms` | **`640–641 ms`** (`CLEAN(GL16)`, `15–16 / 46` frames, `late = 0`, no white flash) |
| Driver PSRAM footprint | `~1.82 MB` | `~2.28 MB` | **`1,518 KB` (`~1.48 MB`)** (+`518 KB` `gray8Canvas` only if borrowed) |
| Internal DMA/DRAM footprint | `~29 KB` (+32 KB LUT) | — | **`55,244 B`** (including `3 × 3,840 B` internal-SRAM `LCD_CAM` bounce ring) |
| `M5GFX` dependency on T5S3 | Required (`M5GFX @ 0.2.20`) | None | None (`[env:lilygo_t5s3_lgfx]` retains `-DFREEINK_USE_SQUID=0` fallback) |

---

## 3. Eight ESP32-S3 silicon & SDK traps uncovered (and how the prototype solves them)

`Tcenova/squid` (`2d2e9f859`) was developed against ESP32-S31 (RISC-V `Xespv`, AXI GDMA, `LCD_CAM` v2 with hardware
`trans_buffer`) on ESP-IDF 6.1, whereas Witch Reader builds T5S3 on **ESP32-S3 (Xtensa LX7, AHB GDMA, `LCD_CAM` v1)**
under `pioarduino` `55.03.311` (**ESP-IDF 5.5 + Arduino 3.3**) with `-flto=auto`. Static disassembly and physical T5S3
bring-up surfaced eight concrete issues:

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
   - **Fix:** Wait until `!(control & SQUID_TPS65185_TEMPERATURE_START) && (control & SQUID_TPS65185_TEMPERATURE_CONVERSION_DONE)`
     (matching `READ_THERM` self-clear per TI `TPS65185` datasheet §8.6.1.10).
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
     - Non-degenerate `ED047TC2` AA tone mapping — at `24 °C`, `ED047TC2`'s impulse vector
       `L = [0, 3, 3, 5, 6, 6, 7, 8, 9, 9, 9, 9, 12, 16, 19, 21]` plateaus across levels `8..11`; light-mode text AA
       should map `(lsb, msb)` `(0,1) → 13` (`16/21 = 0.76`) and `(1,0) → 7` (`8/21 = 0.38`), picture AA to `12` / `6`,
       and Dark Mode text AA (`backgroundIsBlack`) to `moreInk = 12`, `lessInk = 5`.
     - 16-gray `grayLevels() = 16`, `borrowGray8Canvas()`, and `displayGray8Canvas()` with optical `L[0..15]` + $\gamma = 2.2$
       linearization (`LgfxEpdDriver.cpp:259-292`) for sleep covers and images, plus `witchhunt`'s 7-argument
       `displayGray16Image()` signature (`PanelDriver.h:436`).
     - `powerOffBetweenFrames()` / immediate `turnOff` rail drop (`HalDisplay.cpp:693-700`, Sunlight Fading Fix) and
       `refreshVcom()` / `wantsVcomReading()` wiring for NVS-persisted `squid_calibrate_vcom()` (`nvs/squid/vcom_mv`).
7. **ESP32-S3 `LCD_CAM` async FIFO underrun on direct PSRAM → AHB GDMA streaming (confirmed on T5S3 hardware):**
   - Unlike ESP32-S31 (`lcd_ll_enable_trans_buffer`), ESP32-S3's `LCD_CAM` has **no internal hardware `trans_buffer`** and
     **no `LCD_LL_EVENT_UNDERRUN` bit**, and `pioarduino`'s prebuilt `qio_opi` core uses
     `CONFIG_ESP32S3_DATA_CACHE_LINE_SIZE = 32`. On the first hardware flash, direct PSRAM → AHB GDMA streaming at
     `20 MHz` starved `LCD_CAM`'s 32-byte async FIFO under MSPI bus contention, silently shifting the horizontal byte
     stream by `128–256 px` mid-cycle inside `auto_next_frame` and scattering drive pulses across shifted columns.
   - **Fix (`scan_lcd.c` `SQUID_USE_SRAM_BOUNCE`):** Stream through a **3-slot × 16-line internal-SRAM DMA bounce ring**
     (`3 × 3,840 B = 11.5 KB` zero-wait-state internal DMA SRAM, `access_ext_mem = false`, refilled via 32-bit word loops
     inside `IRAM_ATTR` `on_bounce_eof`), eliminating FIFO slips completely while saving ~41 KB internal DMA RAM vs
     per-line GDMA descriptor lists.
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
     `HalPowerManager::mayLowerClock()` during async SQUID scans, `late` stays at `0` with full loop-task overlap.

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
     cached shadow-register read-modify-write, and wrap all SQUID `i2c_read`/`i2c_write` callbacks (`TPS65185 @ 0x68`) in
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

## 5. On-device validation checklist

- [x] **Boot & `scan_lcd` stream bring-up:** Confirmed on `DC:B4:D9:2B:EE:D4` (`pclk = 20,000,000 Hz`,
  `frame_avg = 11,776 µs`, `84.92 Hz`, `late = 0`, zero dummy-byte shift in RGB mode).
- [x] **Internal-SRAM DMA bounce ring under concurrent SD & flash reads:** Verified across boot `CLEAR`, `Home` cover
  loads, and consecutive pre-rendered book page turns (`late = 0`, crisp unshifted alignment).
- [x] **VCOM auto-calibration & NVS persistence:** Calibrated `-1610 mV` via `TPS65185` `ACQ` kick-back on first boot,
  persisted to `nvs/squid/vcom_mv`, and reloaded on warm reboot.
- [x] **Baseline & PIE SIMD refresh latency smoke test (`tools/devctl.py`):** Verified `squid` `83837aa` ESP32-S3
  Xtensa LX7 PIE SIMD assembly kernels (`build_transitions_s3.S`, `render_transitions_s3.S`) on silicon: `375–384 ms`
  (`FAST(DU)`), `618–620 ms` (single-push AA `PARTIAL(GC16)` with unlocked loop-task overlap), `640–641 ms`
  (non-flashing `CLEAN(GL16)` `HALF_REFRESH`), and `1,170 ms` (boot two-pass `CLEAR`), all with `late = 0` even under
  concurrent Background-C HTML/CSS layout.
- [ ] **Extended reading-session soak & ghosting A/B (`lilygo_t5s3` vs `lilygo_t5s3_lgfx`):** Compare text stem weight,
  light-mode & Dark Mode AA fringes, and residual ghosting over 25+ consecutive page turns.
- [ ] **Thermistor temperature bands (`15..38 °C`):** Verify waveform transitions across cool/warm ambient temperatures.
- [ ] **16-gray images & sleep covers:** Verify `borrowGray8Canvas()` / `displayGray8Canvas()` and `displayGray16Image()`
  across sleep covers and inline illustrations without mid-tone banding.
- [ ] **Power rails, Sunlight Fading Fix & deep-sleep current:** Verify 30 s rail-hold auto-shutdown, immediate rail cut
  under `Sunlight Fading Fix` (`turnOff = true`), and deep-sleep current on battery.
- [ ] **Upstream coordination:** Interim hardware report + ESP32-S3 bounce-ring finding posted on
  [`Free-Ink/freeink-sdk#305`](https://github.com/Free-Ink/freeink-sdk/pull/305); contribute upstream patches once soak
  testing finishes.
