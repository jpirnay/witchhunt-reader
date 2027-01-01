# Board Support

The firmware builds for eight supported boards (seven binaries), plus one experimental board (eight binaries in all), from one source tree. The SDK (`freeink-sdk`, a git
submodule) describes each board in a `BoardProfile` in `BoardConfig.h`. The firmware reads the
active profile through `BoardConfig::ACTIVE` and does not hardcode pins.

| Board | MCU | Panel | Input | Dev env |
|---|---|---|---|---|
| Xteink X3 | ESP32-C3 | UC8253 (some batches UC8279), 792x528 | ADC button ladder, tilt sensor | `default` |
| Xteink X4 | ESP32-C3 | SSD1677, 800x480 | ADC button ladder | `default` |
| Xteink X4 Pro | ESP32-S3, 8 MB PSRAM | SSD1677, UC8179 or UC8279 depending on batch, 800x480 | GT911 touch, capacitive Home key, two nav keys | `x4pro` |
| LilyGo T5S3 Pro | ESP32-S3, 8 MB PSRAM | 4.7" 960x540 parallel panel, driven by SQUID | GT911 touch, capacitive Home key, one user key | `lilygo_t5s3` |
| Murphy M3 | ESP32-S3, 8 MB PSRAM | UC8253, 416x240 | CHSC6x touch, Up, Down, Confirm | `murphy` |
| Onyx BOOX Picco | ESP32-S3, 8 MB PSRAM | SSD1677 or SSD2677 (the driver probes), 800x480 | TMA525C touch, Power, Up, Down, slide switch, tilt sensor | `picco`, `picco_stock` |
| Xteink X4 Classic | ESP32-S3, 8 MB PSRAM | SSD1677, UC8179 or UC8279 (probed at boot), 800x480 | seven keys, tilt sensor | `x4c` |
| EEGO Reader A4 | ESP32-S3, 8 MB PSRAM | UC8279C, 768x552 | GSLX680 touch, capacitive Home key, Power, Up, Down | `eego_a4` |

One more board is built as experimental: the Seeed reTerminal Sticky ([Experimental boards](#experimental-boards)).

X3 and X4 share one binary and are told apart at boot (`HalGPIO::begin()`,
`BoardConfig::selectDevice()`). The release env names are in
[Getting Started](./getting-started.md#build). Pin maps and hardware evidence live upstream; see
[Upstream references](#upstream-references). Touch is covered in
[Touch Architecture](./touch-architecture.md).

## Ask what the board can do

Code that behaves differently per board asks a capability question, not which board it is
running on. The predicates live in `lib/hal/HalCapabilities.h` and read the active profile:
`hasHardwareRtc()`, `rtcType()`, `hasTiltSensor()`, `hasI2cFuelGauge()`, `hasAdcBattery()`,
`hasTouch()`, `hasHomeKey()`, `hasBackAndConfirmButtons()`, `inputStyle()`, `hasFrontlight()`,
`hasColorTemperature()`, `sdUsesSpi()`, `panelNeedsHalfRefreshSettle()` and a few more. One reads
the chip instead: `usbTransferWorks()`, because a maker can switch USB off with a fuse on a board
whose profile is the same. Settings follow the same rule: a setting declares the hardware it needs
as a `SettingRequires` value (`SettingInfo.h`), never a board.

Why: `HalGPIO::deviceIsX3()` only tells the two C3 boards apart. On an S3 build `_deviceType` is
never assigned and keeps its default, `X4`, so every `deviceIsX3()` reads false and every
`deviceIsX4()` reads true. A board-name condition does not fail when a board is added. It fails
silently, often later, when the board gains a capability the condition never anticipated: giving
the T5S3 its RTC broke two checks that spelled "has an RTC" as `!deviceIsX3()`. Widening the enum
to name every board multiplies the problem instead of removing it.

Rules:

- Add a predicate to `HalCapabilities.h` when no existing one answers your question. A pure
  addition should leave the `default` build byte-identical; convert call sites in a separate
  commit.
- Board identity is right only for identity: the X3/X4 runtime detection and `selectDevice()`,
  X3-specific USB polling and wake handling, and the GPIO13 battery latch
  (`HalGPIO::isXteinkDevice()`). Genuine silicon quirks key on `ACTIVE.displayController`, with a
  comment saying why; `panelNeedsHalfRefreshSettle()` is the model. Board-support glue that is
  per-board by nature uses the one `BOARD_SUPPORT_OWNS_BUSES` macro.
- Presence is not protocol. `hasHardwareRtc()` is true on the X3 (DS3231) and on the X4 Pro and
  T5S3 (PCF8563 family), which use different registers, so `HalClock` dispatches on `rtcType()`.
  The fuel gauge is the same: BQ27220 on the X3 and T5S3, CW2017 on the X4 Pro and X4 Classic,
  dispatched by the SDK's `BatteryMonitor` on the profile's gauge type.
- The same chip is not the same battery. A CW2017 works out its percentage from an 80-byte profile of
  the battery, which the SDK loads into it; the X4 Pro and the X4 Classic each have their own
  (`Cw2017Cell`). With the wrong one the percentage looks plausible and is wrong.
- A profile can carry data a chip forgets. The BQ27220 keeps Design Capacity in RAM, and a gauge
  that lost power comes back at TI's 3000 mAh default and learns a full-charge capacity against it.
  `HalPowerManager::serviceGaugeCapacityLoad()`, called once per loop pass from `main.cpp`, drives
  the SDK's load (`BatteryMonitor::loadDesignCapacity()`) one short step at a time over about 8 s,
  holding `HalI2cBus::Lock` for each step. The SDK writes only when the gauge needs it. The X3
  profiles set `designCapacityMah` (650 mAh) and the LilyGo T5S3 its 1500 mAh cell (Free-Ink 1e2823a,
  from the 2026-11-27 resync); every other board returns on the first call. Whether a gauge took it shows on
  System Information, which lists a BQ27220's remaining, full-charge and design capacity under Battery (a design
  capacity of `3000` is TI's default, not the cell), and in the serial boot log's `BQ27220 at boot` line. The
  percentage is remaining over full charge, rounded up: on the X3 one step is about 6.5 mAh, and the remaining
  capacity shows a session too short to move it.
- An IMU reads through the SDK's `freeink::Imu` (`HalTiltSensor`), which applies the profile's mount correction
  (`imuSwapXY`, `imuFlipX`, `imuFlipY`). Tilt page turns (`lib/hal/TiltRate.h`) and auto-rotate
  (`lib/hal/OrientationTracker.h`) take its axes in the panel's native frame: X along the long side toward native +x,
  Y toward native +y, Z into the screen. Check a new board with `CMD:IMU` held still in five poses: normally -x, a
  quarter clockwise +y, upside down +x, a quarter counter-clockwise -y, flat face up -z. Set the flags until it does.
- On the ADC-ladder boards (X3, X4) the `InputPins` fields hold ladder indices, not GPIO
  numbers. A test that reads them as pins, for presence or against a GPIO number, answers a
  different question there. Check `inputStyle()` first; `upKeyIsBootStrap()` shows the pattern.

Feature code no longer asks by board name (242f14ced); the Murphy's button defaults still do
(`BoardConfig::isMurphyM3()` in `CrossPointSettings.cpp` and `JsonSettingsIO.cpp`). What still decides by board in the
SDK, `FreeInkDisplay::PanelSel`, is in [future work](../future_work/display-and-refresh.md).

## Build environments

`platformio.ini` composes each env from three layers:

- `[base]`: everything shared, including the SDK hardware libraries.
- `[c3]` or `[s3]`: the MCU family. `[c3]` selects `FREEINK_DEVICE_X4` and `FREEINK_DEVICE_X3`,
  sets `CP_TOUCH_UI=0` and the RISC-V wolfSSL assembly (`WOLFSSL_SP_RISCV32`, which the Xtensa
  assembler rejects); `[s3]` uses `WOLFSSL_SP_SMALL`. `BoardConfig.h` stops the build with
  `#error` if the selected devices span two MCU families, so an env takes exactly one of these.
- `[x4pro_board]`, `[lilygo_board]` and the other `[<board>_board]` sections: the board, shared by its dev and
  release envs. The envs add only the version string and log level. The experimental board's sections sit in a block
  of their own at the end of the file.

The S3 board sections extend `base` and never `firmware_tuned`; the comment on `[firmware_tuned]`
explains why (USB mass storage needs the prebuilt TinyUSB component).

SDK capability macros (`FREEINK_CAP_TOUCH`, `FREEINK_CAP_FRONTLIGHT`, `FREEINK_CAP_WARMLIGHT`,
`FREEINK_CAP_RTC`, ...) are derived in `BoardConfig.h` from the device flags, and an env can
override them with `-DFREEINK_CAP_*`. An SDK hardware library whose macro is off links stub
bodies. That is the RTC trap: when the T5S3 was brought up, `FREEINK_DEVICE_LILYGO` was missing
from the default `FREEINK_CAP_RTC` list, so the `Rtc` library linked stubs and `begin()` always
returned false even with a correct profile. `[lilygo_board]` still sets `-DFREEINK_CAP_RTC=1`
explicitly. Giving a board a peripheral therefore takes three things: the profile entry, the
capability macro, and a HAL path that dispatches on the right type.

## Bus ownership

**I2C.** `HalI2cBus` owns both start-up and serialisation of the shared I2C bus.

- `HalI2cBus::ensureBusStarted()` runs once in `setup()`, right after `gpio.begin()`. On a touch
  board the SDK's `InputManager` has already started the bus for the GT911 during
  `inputMgr.begin()`. A second `Wire.begin()` on the same port breaks the ESP-IDF `i2c_master`
  driver, and every later transaction fails with `ESP_ERR_INVALID_STATE`. So the owner stands down
  when touch already holds those pins or when `BOARD_SUPPORT_OWNS_BUSES` is set (T5S3), and
  otherwise starts the bus from the gauge or sensor pins in the profile (X3). Where touch owns the
  bus, the gauge runs at the touch driver's clock.
- `HalI2cBus::Lock` serialises access across tasks. Why that is needed, and why it compiles to
  nothing on the C3, is in
  [Touch Architecture](./touch-architecture.md#i2c-bus-and-the-input-sampler).
- The T5S3's board-support layer drives its PCA9535 expander and TPS65185 panel PMIC under a
  mutex of its own, from the display driver's task on every refresh (SQUID's worker). `main.cpp` passes
  that mutex to `HalI2cBus::adoptMutex()`, so one lock covers the whole bus. With two mutexes a rail
  power-up can collide with another transfer: LovyanGFX, the driver before SQUID, then clocked a frame
  out with the high-voltage rails down.

Never call `Wire.begin()` from a peripheral driver: a peripheral is one user of a shared bus, not
its owner.

**SPI.** Only the C3 pre-claims the SPI bus, in `HalGPIO::begin()`, because there the panel and
the SD card share it and nothing else claims it. `SPIClass::begin()` keeps the first caller's
pins, and on every other board the SDK display driver, `SDCardManager` or the board-support layer
gets there first. `HalStorage` takes the SPI bus lock only when the SD card really shares the
display's SPI bus (`sdSharesDisplaySpiBus()`); the X4 Pro's SD card is on SDMMC and shares
nothing.

Where the card has an SDMMC bus, `setup()` starts the panel on the other core while the card mounts and the settings
load (`HalDisplay::startBesideCard()`), and `HalDisplay::begin()` waits for what is left. That needs more than two
buses: no power switch or reset that the mount touches may reach the panel. On the EEGO A4 the mount decides whether
GPIO6 powers the panel or the card, so it starts them one after the other. Check a new board's schematic for this
before `HalCapabilities::panelStartsBesideCard()` takes it in.

## Dual-core S3

The C3 is single-core RISC-V and the S3 dual-core Xtensa. Code that only held because of the C3:

- `taskENTER_CRITICAL(nullptr)`. The single-core port ignores the mux and disables interrupts;
  the dual-core port takes a real spinlock and asserts it is not null. It boot-looped the X4 Pro.
  Always pass a real `portMUX_TYPE` (`activityStateMux` in `ActivityManager.cpp`).
- Unpinned tasks. `ActivityManager::begin()` pins the render task to core 1 on dual-core parts,
  so long renders and cover decodes stay off CPU 0's idle watchdog. Decide the core for any new
  long-running task.
- Architecture-specific code. Deep-sleep wake branches on SoC capability
  (`SOC_PM_SUPPORT_EXT1_WAKEUP` or `SOC_GPIO_SUPPORT_DEEPSLEEP_WAKEUP`, in `HalPowerManager`), and
  the panic backtrace in `HalSystem.cpp` on `__riscv` or `__XTENSA__`. Both have an `#error`
  default. Branch on capability, not on the chip name.
- Light-sleep ticks. IDF's dual-core FreeRTOS winds pended ticks down only on core 0, and the idle loop
  light-sleeps on core 1, so `xTaskCatchUpTicks()` there only queued them. The next flash operation
  (`spi_flash_op_block_func()`) then wound every tick since in one critical section: an interrupt watchdog on CPU0,
  on the Murphy at the first flash read after light sleep. `HalPowerManager::lightSleep()` hands each slice's ticks
  to core 0 (`catchUpTicksOnCore0()`, #812).

## PSRAM

All seven S3 board sections (`x4pro_board`, `lilygo_board`, `murphy_board`, `picco_board`, `x4c_board`, `sticky_board`, `eego_a4_board`) set `-DBOARD_HAS_PSRAM`. Six override the PSRAM variant through `board_build.arduino.memory_type` (`qio_opi` with `flash_mode = qio` on `x4pro_board`, `lilygo_board`, `murphy_board`, `picco_board`, `x4c_board` and `eego_a4_board`), while `sticky_board` leaves `memory_type` at the `esp32-s3-devkitc1-n16r8` board manifest default. The T5S3 cannot run without PSRAM: its 960x540 framebuffer does not fit in internal
RAM.

`flash_mode` picks the bootloader, and the bootloader switches the flash to two or four data lines. On a Murphy
(2026-12-24) a chapter build took 3.40 s on two lines (DIO) and 2.39 s on four (QIO); page turns did not change. The QIO
app on the DIO bootloader took 3.39 s, so an OTA or SD-card update, which leaves the bootloader alone, brings no gain: it
takes a USB install of the full image. On a Picco under our table (same day, same chapter) it was
2.65 s against 1.85 s. Onyx's own bootloader runs the flash on four lines too (`SPI_MEM_CTRL_REG(0)` read on the unit)
and gave the same 1.85 s. 1 MB read through the cache took 66.5 ms on two lines, 38.7 ms on four and 17.3 ms from
PSRAM. With an SD font (Bitter) the build took as long with the font in the flash area as in its PSRAM image, so the
time is not the font's reads. On an X4 Pro (same day, same chapter, portrait) the build took 3.65 s against 2.52 s, the
chapter file was the same byte for byte, and page turns did not change.

The X3 and X4 cannot follow. The C3's third and fourth flash data lines are GPIO12 and GPIO13, and both boards use them:
GPIO12 selects the SD card, GPIO13 holds the battery latch (X4) or switches the SD card's power (X3). Their flash clock is
already at the chip's maximum, 80 MHz.

**The C3 cache's hardware read-ahead makes a chapter build slower.** The ICache can load the next line by itself
("autoload", `EXTMEM_ICACHE_AUTOLOAD_CTRL_REG`; off by default, and the ROM header tells applications not to call its
functions). Tried on an X3 (2026-12-24, test build, not in the tree), with `parse=` of the same chapter, off and on in turn:

| Read-ahead | `parse=` |
|---|---|
| Off | 2.89-2.91 s (3 builds) |
| On a miss | 3.44 s (2 builds) |
| On a miss and on a hit | 3.63 s (1 build) |

A 1 MB sequential read took 68 ms either way. Whoever tries again: the enable bit goes back to off within a second of
normal use, so switching it on once measures off against off. These builds switched it on again every 0.25 s or so.

### Instruction cache

The S3 boards run with a 32 KB instruction cache, not the prebuilt Arduino core's 16 KB (`CP_S3_ICACHE_32KB` in `[s3]`).
The app sets the size at its start, not the bootloader, so an OTA or SD-card update brings it.
`src/platform/S3InstructionCache.cpp` says what knows the size and how each is changed without rebuilding the core;
`scripts/s3_icache.py` does the link side and checks every image.

Measured on a Murphy, a T5S3 and an X4 Pro (2026-12-31, ESP-IDF 6.1.1, QIO bootloader). One image that starts with
either size, so that the code sits at the same addresses: cold builds of one chapter of Pride and Prejudice (672, 160
and 320 pages), six each, in the order 32, 16, 16, 32; 20 page turns each. The deep pages (600, 140 and 280) are from
two openings each. With 16 KB, then with 32 KB:

| | Murphy | T5S3 | X4 Pro |
|---|---|---|---|
| `parse=` | 8.29 -> 5.93 s (-29%) | 7.05 -> 5.48 s (-22%) | 6.93 -> 5.48 s (-21%) |
| Instruction cache misses in the chapter | 4.72 -> 2.49 M | 3.70 -> 2.23 M | 3.75 -> 2.39 M |
| A deep page of a chapter not laid out yet, until shown | 9.73 -> 7.46 s | 7.45 -> 5.92 s | 9.37 -> 7.99 s |
| First page of that chapter, until shown | 2.50 -> 2.48 s | 1.77 -> 1.58 s | 3.77 -> 3.79 s |
| Page turn, press to panel done | 633 -> 628 ms | 696 -> 681 ms | 819 -> 800 ms |

So a miss costs about 1.1 us. A page turn is mostly the panel's time, and the first page is shown while the rest of its
chapter is laid out: they gain 0.02 s and 0.2 s at most.

The price is 16 KB of internal RAM. Free internal RAM, the same source linked for 16 and for 32 KB:

| | Murphy | T5S3 | X4 Pro |
|---|---|---|---|
| Home after a start | 190.2 -> 173.8 KB | 133.3 -> 117.0 KB | 191.7 -> 175.3 KB |
| Lowest in the TLS update check | 120.7 -> 104.2 KB | 63.4 -> 47.1 KB | 120.8 -> 104.5 KB |
| Lowest in a 3 MB WebDAV transfer | 114.3 -> 97.9 KB | 56.3 -> 43.1 KB | 117.9 -> 102.6 KB |
| Lowest while a chapter is laid out with Bluetooth on | 105.3 -> 88.8 KB | 42.8 -> 26.3 KB | 105.8 -> 89.5 KB |

The T5S3 has the least to spare. In a book with Bluetooth on it had 57 KB free at 32 KB (73 KB at 16), which is below
what a background KOReader sync asks for (`src/network/WifiSessionVerdict.h`), so the radio steps aside for every such
sync, not only after an earlier Wi-Fi session. After two Wi-Fi sessions the radio still started in a book, with 6.5 KB
more free than `BleRadioPolicy` asks for (22.9 KB at 16). Look at that board first when something new takes internal
RAM.

So the T5S3 alone runs the shaping engine from flash (`CP_SHAPER_IN_IRAM=0` in `[lilygo_board]`), which returns 7.2 KB.
The tables above are from before that. With the 32 KB cache, engine in IRAM, then in flash: Home after a start 117.0 ->
124.2 KB, in a book with Bluetooth on 57.2 -> 64.5 KB, lowest while a chapter is laid out with Bluetooth on 24.9 -> 33.2 KB
(one run each). A background sync asks for 67.6 KB, so the radio still steps aside for it. Hindi and Arabic chapters take
8-10% longer to lay out (`docs/text-shaping.md`, "The face and its plans").

The cache measured the same way on a Picco, an X4 Classic and an EEGO A4 (2027-01-01): a chapter of 225, 231 and 212
pages, four builds and 20 page turns with each size; the deep pages (210, 215 and 200) are from two openings each. With 16 KB, then with 32 KB:

| | Picco | X4 Classic | EEGO A4 |
|---|---|---|---|
| `parse=` | 5.50 -> 4.19 s (-24%) | 6.31 -> 4.70 s (-25%) | 6.24 -> 4.71 s (-25%) |
| Instruction cache misses in the chapter | 3.20 -> 1.94 M | 3.25 -> 1.95 M | 3.65 -> 2.23 M |
| A deep page of a chapter not laid out yet, until shown | 7.09 -> 5.69 s | 9.08 -> 7.75 s | 8.29 -> 6.76 s |
| First page of that chapter, until shown | 1.96 -> 1.82 s | 3.98 -> 3.82 s | 2.96 -> 2.88 s |
| Page turn, press to panel done | 535 -> 520 ms | 794 -> 776 ms | 748 -> 724 ms |

Their free internal RAM, read with 32 KB only. None of them comes near the T5S3's figures:

| With 32 KB | Picco | X4 Classic | EEGO A4 |
|---|---|---|---|
| Home after a start | 170.7 KB | 180.3 KB | 172.9 KB |
| Lowest in the TLS update check | 100.7 KB | 109.9 KB | 111.4 KB |
| Lowest in a 3 MB WebDAV transfer | 96.8 KB | 104.8 KB | 104.4 KB |
| Lowest while a chapter is laid out with Bluetooth on | 81.0 KB | 95.6 KB | 97.2 KB |

Light sleep, deep sleep (ended by a timer), Bluetooth, TLS, Wi-Fi and USB Drive ran with it on all six, over USB with the
serial test API. By hand, sleep and wake by the Power button, and touch where the board has it, worked on all six
(2027-01-01), on the Murphy with a build on ESP-IDF 6.1.1 from before the cache. Not run with it: the Sticky, and the
front light by hand.

### Memory

No code asks for PSRAM explicitly. The prebuilt Arduino variants set `CONFIG_SPIRAM_USE_MALLOC`
with `CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=4096`, so on the S3 boards every plain allocation over
4 KB lands in PSRAM first and smaller ones stay internal. That is the allocator's default, not a
policy. Two consequences:

- Internal RAM is the scarce pool on S3. Heap watermarks there read
  `heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)` (`scarceHeapWatermark()` in
  `EpubReaderActivity.cpp`); a total that includes 8 MB of PSRAM hides real dips.
- Never take the CPU clock of a PSRAM board below 80 MHz. The bus (APB) clock drops with it there, and a drop
  to 10 MHz reset the T5S3 (`TG1WDT_SYS_RST` right after "Going to low-power mode"). 240, 160 and 80 MHz leave
  the bus clock at 80: 20,000 switches among them on a Murphy, with the other core checking PSRAM, went without
  an error (2026-12-23). These boards wait at 80 MHz (`lib/hal/IdleClock.h`). The T5S3 stays at full speed
  while a refresh runs, because its CPU computes the waveform.

## Display: ask the driver

The reader picks its anti-aliasing strategy from what the display path can do, not from the board:

- single push, when `renderer.supportsGrayFrame()` (always on the T5S3, and on
  text pages with Fast anti-aliasing on X4 Pro / X4 Classic UC8179 & UC8279, Murphy M3, Picco
  SE0400, and EEGO A4): the gray planes are captured during the page render and the page goes out in
  one graded waveform;
- inline, when `renderer.supportsAsyncRefresh()` and the async refresh frees the frame buffer
  (`!asyncRefreshHoldsFrameBuffer()`): the LSB plane is rendered while the B/W waveform runs (X4, X4
  Pro, X4 Classic, SSD1677 Picco, Sticky);
- deferred: everything else, including the X3, any panel that cannot overlap a refresh, and a panel
  whose driver learned to overlap after its deferred pass was checked on the device
  (`HalDisplay::keepsDeferredGrayPass()`: the Picco's SE0400, the Murphy's UC8253, the EEGO A4's UC8279C). A driver
  that starts to return true from `supportsAsyncDisplay()` would otherwise move its panel to the inline pass by that
  alone.

`EpubReaderActivity::usesDeferredAa()` holds the inline/deferred split. It used to be
`!renderer.isX3()`, which sent the T5S3 down the inline path on a driver that cannot overlap, so it
paid every AA write on top of a blocking refresh. The single-push design is described in
[Touch Architecture](./touch-architecture.md#t5s3-single-push-grayscale) and
[LilyGo T5 S3 display stack](../lilygo-t5s3-display-stack.md).

The X4 Pro's and X4 Classic's panel controllers vary by production batch. `HalDisplay::startPanel()`
(invoked via `startBesideCard()` or `begin()`) calls `freeink::applyXteinkDisplayController()` on
non-C3 boards to resolve the controller before the driver is chosen; without it a UC81xx unit is
sent SSD1677 command streams and shows no image.

## Xteink X4 Pro

- Keys: two nav keys on GPIO0 and GPIO7, mapped to Up and Down (the page pair), and Power on
  GPIO3, all active-low digital inputs. There is no Back, Confirm, Left or Right key: Back and
  Confirm come from the capacitive Home key (tap = Confirm, hold = Back, routed in `HalGPIO`) and
  from touch. GPIO0 is the ESP32-S3 boot strap, and holding it through a reset enters ROM download
  mode, so no boot-time key combination may use it (`HalCapabilities::upKeyIsBootStrap()`).
- I2C: GT911 touch (0x5D), BM8563 RTC (0x51, PCF8563-compatible) and CW2017 gauge (0x63), all on
  bus 0, SDA39/SCL38.
- SD card: native SDMMC, 1-bit, mounted by the SDK's `SdmmcBlockDevice`
  (`USE_BLOCK_DEVICE_INTERFACE=1`).
- USB: no detect pin is known (`usbDetect` is unassigned), so USB presence comes only from USB
  start-of-frame activity.
- Frontlight: two LEDC PWM channels, `FrontlightConfig{8, 25000, 10, true, 9}` in the SDK profile.
  - GPIO8 is the primary (brightness, cool) channel and GPIO9 the warm channel. The SDK records
    this as confirmed on hardware; if a unit ever shows the warmth direction inverted, the pair is
    reversed in the profile.
  - 25 kHz, 10-bit, both channels active-high (init drives the pin low for off). The OEM bring-up
    dump used 10 kHz; stock firmware 7.0.8 uses 25 kHz, and the SDK follows it.
  - The OEM firmware uses LEDC channels 4 and 5.
  - OEM NVS keys, should anyone import stock settings: `lightWarmValue`, `lightColdValue`,
    `lightCT`, `lightBri`, `lightOn`.
  - `FREEINK_CAP_WARMLIGHT` is derived from `FREEINK_DEVICE_X4PRO`; at runtime
    `HalCapabilities::hasColorTemperature()` reads the profile's `gpioWarm`.

## LilyGo T5S3

- Board-support layer: `BoardT5S3::begin()` (SDK `libs/hardware/BoardT5S3`) runs first in
  `setup()`, before `gpio.begin()`. It starts the I2C and SD SPI buses, deselects the LoRa radio
  that shares the SD bus (an undriven chip select there corrupts SD transactions), powers down
  LoRa and GPS, configures BOOT, and registers the expander's user button through
  `InputManager::setButtonHook()`. Without it the board has no working buttons.
- Keys:

  | Key | Wiring | Role |
  |---|---|---|
  | BOOT | GPIO0 | Power |
  | User key (silkscreen "IO48") | PCA9535 expander IO1_2, read by the button hook | Down |
  | Home | GT911 capacitive key, status bit 0x10 | tap = Confirm, hold = Back |
  | PWR | on no GPIO and no expander line (vendor pin map): the BQ25896 charger's /QON input (schematic) | not readable; turns the board on again after Power Off (`HalPowerManager::cutBatteryAtCharger()`), as does a cable |
  | RST | ESP32 EN pin | hardware reset |

- Why the Home key carries Back: the board has no Back key, and no `BUTTON_ACTION` produces Back,
  so Back has to come from the input-mapping layer. A hold rather than a double tap, because any
  double action makes `ButtonEventManager` delay every single click by its double-click window
  (`DOUBLE_WINDOW_MS`, 300 ms). `HalGPIO::begin()` routes the key only to the roles the board has
  no pin for, and `HalGPIO::sampleOnce()` injects it into the button accumulators before they are
  latched, so `wasPressed()` readers and `ButtonEventManager` both see it. The hold fires on the
  SDK's long-press signal (`HOME_KEY_LONG_PRESS_MS`, 700 ms), which arrives while the key is still
  down and is never followed by a tap.
- Vendor button lists are a lower bound. The vendor wiki does not mention the Home key; it was
  found by tracing the GT911 status bit. Probe the hardware.
- Reset button: the board has no USB-detect pin, so `HalGPIO::getWakeupReason()` once read a RST
  press (a power-on reset) as a power-button wake, the wake check failed, and `setup()` put the
  board straight back to sleep. It looked frozen. The power-wake inference now requires a usable
  USB-detect pin. Flash mode was ruled out: qio and dio behave the same.
- I2C: GT911 (0x5D), BQ27220 gauge (0x55), BQ25896 charger (0x6B), PCF8563 RTC (0x51), plus the
  board layer's PCA9535 and TPS65185, on SDA39/SCL40.
- SD card over SPI (SCLK14, MISO21, MOSI13, CS12), shared with the LoRa radio and held at 20 MHz
  by `HalStorage::begin()`. 40 MHz, the SDK's default, was measured on one board with one card (2026-12-31): no wrong
  byte in about 116 MB read and 8 MB written.

  | | 20 MHz | 40 MHz |
  |---|---|---|
  | Read in 32 KB pieces | 1,770 KB/s | 2,848 KB/s |
  | Read in 4 KB pieces | 1,380 KB/s | 1,965 KB/s |
  | Read in 512-byte pieces | 493 KB/s | 524 KB/s |
  | First open, 1.6 MB book | 2.14 and 2.15 s | 2.03 and 2.14 s |
  | First open, 9 MB book of 1,732 chapters | 5.43 and 5.47 s | 4.92 and 5.13 s |

  It stays at 20 MHz: a book opens hardly faster, and the card runs without CRC, so a card that is not up to 40 MHz
  could hand over wrong data unnoticed.
- Frontlight: one channel, a PT4103 boost enable on GPIO11, 1 kHz and 12-bit. The SDK profile
  explains why not 5 kHz.

## Onyx BOOX Picco

Profile `PICCO` in the SDK, recovered from the retail firmware by upstream; the board was brought up in CrossPoint
(PR #3947, Justin Mitchell). Read from a retail unit here (2026-11-13): ESP32-S3 rev v0.2 with 8 MB embedded octal
PSRAM (eFuse vendor AP_3v3), 16 MB GigaDevice quad flash, no secure boot, no flash encryption, download mode enabled.
Its panel is an SE0400NQW47 on an SSD2677 (the driver's probe, boot log).

- Keys: Power on GPIO2 (the deep-sleep wake), Up GPIO21, Down GPIO9, all active-low. The SDK carries GPIO5 as
  Confirm; what drives it on the device is not known. There is no Back key and no Home key, so a press of Power
  defaults to Confirm and a double press to Back (`CrossPointSettings::applyDeviceButtonDefaults()`, actions
  `BTN_CONFIRM` and `BTN_BACK`); touch and the hint boxes do the rest.
- Slide switch on GPIO6, read and debounced by the SDK (`InputManager::isToggleSwitchOn()`). The **Slide Switch**
  setting binds it to the reading light (default), Dark Mode, touch (off is Touch Lock, #877) or nothing; `applySlideSwitch()` in `main.cpp` sets the
  bound function at the first loop pass, when the switch moves and when the binding changes.
- I2C bus SDA7/SCL8, shared: TMA525C touch (0x24), the warm/cool LED driver of the light (0x38), PCF8563-class RTC
  (0x51), QMI8658 IMU (0x6A) and the SGM41562 charger (0x03). The light is the SDK's `PiccoDualLed` backend: it is
  present only once `begin()` found it on the bus, every write holds `HalI2cBus::Lock` (the input sampler polls touch
  on that bus), and it keeps its output through deep sleep, so `HalFrontlight::prepareForDeepSleep()` switches it off.
  The IMU needs no mount flags: `CMD:IMU` read the panel's native frame in the poses (2026-11-16), and auto-rotate was
  checked by hand on the unit in all four orientations.
  `HalPowerManager::begin()` sets up the charger as the stock firmware does (4.35 V charge voltage).
- Power Off has the SGM41562 cut the battery off (REG06 bit 5), which it does one second after the command. Its datasheet
  (January 2022) names two ways back: its nINT pin held low for 2 s, or power on its input. Power is wired to nINT:
  after the cut a short press did nothing and a long one started the board, with `ESP_RST_POWERON` and no wake cause
  (one unit, 2026-12-31). The RTC went on through it.
- Battery on the ADC (GPIO1, divider 2); no fuel gauge. No USB detect pin, so `HalGPIO::isUsbConnected()` sees the
  host link only. The charging bolt asks `HalPowerManager::isExternalPowerPresent()`, which also reads the charger's
  input-present bit (SGM41562 REG08 bit 1, as stock), so a wall charger shows it; the T5S3's BQ25896 answers the same
  way (`HalCapabilities::chargerReportsInputPower()`).
- SD card: native SDMMC, 4-bit. GPIO0 is a peripheral power rail (active low), not a boot key.
- USB: the stock firmware enumerates as a TinyUSB mass-storage device with no serial port. Holding Power and Volume
  Up (+) for more than 10 s makes it erase otadata and restart into Onyx's recovery (`safeboot`, "Recovery v1.0"),
  which brings up USB Serial/JTAG; esptool's default reset then reaches the ROM loader (`--before no-reset` does not,
  recovery is running). Witch Reader keeps USB Serial/JTAG as its USB personality (`ARDUINO_USB_MODE=1`, as on the
  X4 Pro) and switches the PHY to TinyUSB only for USB Drive.

### Two partition tables

One `firmware.bin` runs under either; an app image does not depend on the slot it is in.

| | `partitions.csv` (ours) | Onyx's stock table (`partitions_picco.csv`) |
|---|---|---|
| Install | `pio run -e picco -t upload`, or `full-install-picco.bin` / the flasher's Full install | `pio run -e picco_stock -t upload`: the app at 0xE0000 and otadata at 0x15000 (`scripts/stock_table_upload.py`), or the flasher's Update only, which writes the same (`appTarget()`, `otadataSelectingFirstSlot()` in `flasher/lib.js`) |
| Kept | nothing of Onyx's | Onyx's bootloader, NVS, `safeboot` recovery (0x20000) and spiffs |
| Updates | OTA, SD Firmware Update, Up + Power recovery boot | none from the device: one app slot, so `ota_boot::idleAppPartition()` is null and the System Update rows and the recovery boot are not offered. Over USB, as installed |
| Flash area | the `spiffs` partition | the PSRAM image on the card: the stock 512 KB `spiffs` holds the stock firmware's data and is left alone (`FlashArea.cpp`) |

Onyx's bootloader has no fast path for a deep-sleep wake. Ours skips the app image check there
(`CONFIG_BOOTLOADER_SKIP_VALIDATE_IN_DEEP_SLEEP`); Onyx's checks the whole image on every boot (read from a flash dump).
On a power-on that is 958 ms before the app starts, on a wake 982 ms. A tap of Power is over by then, so
the wake gate takes the wake source's word for the press (`HalGPIO::startWakeGate()`, #1157). By the
code, two things stay different from our bootloader (neither was tried): a wake by a hold counts its 400 ms after that
check, and a double press that is over before the app starts does not wake.

The stock boot chain: the stock `app` (ota_0) normally runs. Blank otadata makes the bootloader start `safeboot`, which
offers an SD-card install of `/update/firmware.bin` and a Restart that selects the app again. A full stock image can
only come from a dump of the unit itself: Onyx's firmware cannot be downloaded anywhere. Take one before the first
install (`esptool --no-stub read-flash 0 ALL`, then `verify-flash` against it); restore with `write-flash 0x0`.

## Xteink X4 Classic and EEGO Reader A4

Built as experimental from 2026-11-27, without a unit; supported since 2026-12-11, when both came here. Their profiles
come from the SDK, and upstream CrossPoint ships both: the X4 Classic since its #3279 (Justin Mitchell), the A4 since
#3887 (Uri Tauber). The board tags (`x4c`, `eego_a4`) are upstream's, so an upstream image and ours can replace each
other on a unit.

What each needed in the firmware, beyond its envs:

- **X4 Classic:** `-DCP_TOUCH_UI=0`. It is the first S3 board without a digitiser, and `MappedInputManager.cpp`'s
  static assert holds that flag to `FREEINK_CAP_TOUCH`. On a UC8179 panel it has the X4 Pro's one-pass text and 16-level
  sleep pictures: from a page turn to a still screen 1.15 s on the unit here, 1.69 s with the gray as a second pass
  (2026-12-11). A UC8279 panel takes the X4 Pro's one-pass text as well and an SSD1677 panel the X4's; neither has run
  here. Up is GPIO0, a boot strap; `upKeyIsBootStrap()` already moves
  the recovery combo to Down. The battery gauge got the X4 Pro's profile until 2026-12-16, as the factory firmware
  did; it now gets the one Xteink's firmware loads since 20261124 at the latest. The unit here starts with it and shows
  a percentage (2026-12-16, at 100 %); how far the two profiles differ at half charge has not been measured.
  The flash is read over four data lines (`flash_mode = qio`, "PSRAM" above): a chapter build took 3.8 s against about
  4.5 s on two (2026-12-24, the unit here), with a bootloader from a USB install of the full image.
- **EEGO A4:** the Power key is active-high behind an external pull-down, so the raw reads, the pull and the deep-sleep
  wake level follow the profile (`HalGPIO::powerPinPressed()`, `configurePowerPin()`, `powerPinActiveHigh()`); every
  other board is active-low, and reads exactly as before. The panel powers down about 600 ms after every refresh
  (`HalCapabilities::panelRestsPoweredOff()`), because upstream found the glass fuzzes while powered. It also runs at
  the VCOM voltage it measures itself: 0x42 on the unit here, where stock sends 0x32 to every panel. The first three
  sleeps on USB power take a reading each, about 10 s longer (`SleepActivity::readPanelVcom()`). In deep sleep the
  touch controller is halted and held in reset (`HalGPIO::parkTouchForSleep()`). The profile's Wi-Fi TX cap (15 dBm) is applied on every STA and AP start, ported from upstream #3993. Its case rounds
  the panel's corners: chrome that sits in one asks `GfxRenderer::getCornerClearance()` (`PanelCorners.h`), which
  answers 0 on every other board. Text pages go out in one refresh (`supportsOnePassText()`): 0.69 s from the key to
  the finished page on the unit here, against 2.2 s as a B/W page with the gray after it. Pictures ask for every gray
  (`OverlayFullToneScope`): the panel's gray pass otherwise draws the dark one black. B/W frames return while their
  waveform runs (`Uc8279cA4Driver::displayStart`, 2026-12-12): the busy indicator came back in 36 to 86 ms on the unit
  here, where it held the next screen up by 1.03 s before. A one-pass page that was not pre-rendered goes out the same
  way (`displayGrayFrameStart`): its push returned after 95 ms instead of 645 ms. A pre-rendered page still blocks
  (`displayGrayscaleFrame`), and a page with pictures has not run this way on the unit. Page turns were no faster for
  it at first: a turn pressed during the waveform kept the loop task waiting on the bus lock, which the render task
  holds while it waits the refresh out. A build that logged every lock wait found it in the turn's early power-on
  (`HalDisplay::beginPanelPowerOn()`, 550 ms) and then in the reader's progress save, a card write (540 ms). Neither
  takes the lock now while a refresh is pending: with 8 presses 0.4 s apart, the last page was drawn 1.08 s after the
  last press instead of 1.63 s, and no press waited more than 20 ms for the loop (2026-12-12). Taking the card off the
  lock (it has an SPI host of its own here) changed nothing by itself, because the power-on waited first. Since
  2026-12-21 a page and a menu follow each other without a controller reset (menu to page 2.15 s to 1.88 s, page to
  menu 1.10 s to 0.95 s), and the panel powers up while a page is drawn (back 0.91 s to 0.84 s); why four-gray
  pictures and a wake keep their extra steps is in the SDK's `docs/eego-a4-support.md`.
  The flash is read over four data lines (`flash_mode = qio`, "PSRAM" above): a chapter build took 2.9 s against 3.8 s
  on two (2026-12-24, the unit here), with a bootloader from a USB install of the full image. The unit's flash had its
  quad-enable bit off; the QIO bootloader set it, and it stays set.

What ran on 2026-12-11, over USB with the serial test API unless it says otherwise:

| | X4 Classic (UC8179 panel) | EEGO A4 |
|---|---|---|
| Boot to Home, card, settings, Library, File Transfer screen | yes | yes |
| A book opens, pages turn, pictures and tables | yes | yes |
| Hardware clock | reads; wrong until the first time sync | yes |
| Motion sensor | sane values | none fitted |
| Front light, Wi-Fi scan | no light; scan not run | both |
| Touch | none fitted | yes, by hand; Home key too: tap Confirm, hold Back |
| Four orientations | the reader page | the reader page and its bars |
| Key hints | at the keys, as measured on the case | at the keys, as measured on the case |
| USB Drive on Linux: 6 MB written and read back, 25 s mounted and idle, ejected, back on the serial port | yes | yes |
| On battery: 20 quick taps after a few idle seconds | no touch | all registered, by hand |
| On battery: sleep and wake by Power, touch after the wake | not run | yes, by hand |
| OTA, battery life | not run | not run |

Both have since run Wi-Fi (the TLS update check, WebDAV 3 MB both ways), Bluetooth on and off, light sleep and a deep sleep
that a timer ends, over USB (2026-12-31 and 2027-01-01, ESP-IDF 6.1.1). By hand, both slept and woke by the Power button
(2027-01-01).

What is marked "not run" is still owed. What else is known to be missing:
[future work](../future_work/newer-boards.md).

## Experimental boards

One board is built and published before it has had the device run the supported ones get, because users asked for
binaries: the **Seeed reTerminal Sticky** (S3, SSD1677 800x480, GT911 touch, SD on the panel's SPI bus; envs `sticky`,
`sticky_gh_release[_rc]`; release files `firmware-sticky.bin`, `full-install-sticky.bin`). Its profile comes from the
SDK (vendor sources), upstream ships it since #2481 (Justin Mitchell), and the board tag is upstream's. Nobody here
has run it. What "experimental" means in practice:

- CI builds the dev env on every pull request, and a break there fails the PR like any other board.
- `release.yml` and `release_candidate.yml` publish it with `continue-on-error`, so a failing leg leaves its images
  out instead of stopping the release. Only a unit someone flashed with one of our builds asks this repository for
  updates, so the OTA reaches only the people who chose to install one.
- It is marked wherever a user picks a binary: the README, the release notes, and System Information on the device
  ("Board support: Experimental", from `-DCROSSPOINT_EXPERIMENTAL_BOARD=1` in the board's section of
  `platformio.ini`). The web flasher has such a mark too (`experimental` in `flasher/lib.js` labels the board and
  shows a warning), but does not list the Sticky: its USB port is a WCH serial bridge, and the port picker shows
  Espressif's vendor ID only. The README gives the esptool commands.

It needed nothing in the firmware beyond its envs. Logs reach the bridge through the ROM console
(`FREEINK_LOG_TRANSPORT` in the SDK); the latches are held and the switched rails cut in sleep by the code every board
runs. There is no USB Drive (`FREEINK_CAP_USB_MSC` stays off), and the serial test API reads the native USB port, so
it hears nothing. The flash size is not documented; the env takes the 16 MB layout upstream ships.

What is known to be missing, and what graduating a board takes: [future work](../future_work/newer-boards.md).

## Gotchas

- Idle light sleep, touch and the front light. `HalPowerManager::lightSleep()` declines on a board with a PWM
  frontlight while the light is lit and would go dark, or while its touch cannot wake the chip
  (`lib/hal/LightSleepGate.h`, counted in `rejFrontlight`).
  - Murphy M3: its CHSC6x pulses its data-ready line; it is armed as a low-level wake (`HalGPIO::armTouchWake()`),
    with the pin's edge interrupt off while the level type is set. Without it a test build missed about every second
    tap. With the light off it light-sleeps: 96 % of 27 minutes on Home, on battery (#812). `FREEINK_FRONTLIGHT_LS`
    lets it sleep with the light on too; the PWM runs from the crystal, as on the X4 Pro below. `CMD:LSLEEP` on Home
    with the light at 60 %: 18.5 of 20 s asleep, none before.
  - X4 Pro: `FREEINK_GT911_INT_WAKE` has the GT911 hold its INT line low from a report until it is read, so no tap
    falls between two polls. With every key a wake too, a slice is 250 ms instead of 50: 98.5 % of the time asleep,
    against 96 %. Unplugged, 20 taps and 5 key presses a few seconds apart turned 25 pages, with 39 of the 69 s
    asleep. The chip stays awake while a report waits or a finger is down. `FREEINK_FRONTLIGHT_LS` keeps the light's
    PWM running from the crystal, because RC_FAST is too slow for 25 kHz at 10 bits. On camera at 60 % the light's
    brightness varied by 0.03 % asleep and 0.02 % awake, at the same mean.
  - T5S3: `FREEINK_GT911_INT_WAKE` as on the X4 Pro. Its user key (IO48) sits on the PCA9535 expander, whose one
    interrupt line is armed as a wake (`HalGPIO::expanderKeyWakePin()`). The chip itself drives this panel, so it sleeps
    only once no refresh or rest between two is under way and the panel's supplies are off
    (`HalDisplay::panelNeedsChip()`, counted in `rejPanel`); the SQUID driver answers that, the LovyanGFX one always
    says no. On Home with the light off: 37.5 of 40 s asleep in slices of 250 ms. Battery current by the fuel gauge
    with the charger's input cut off, one board: 41 mA awake and 10 to 11 mA asleep with the light off, 43 and 14 mA
    with it at 5 % (2026-12-31). Short taps, its keys and the lit light were tried by hand on battery.
  - A sleeping chip answers nothing on USB, though its pull-up stays on. A host that holds the port open then resets
    the device and gives it up until it is plugged in again: close the port before a `CMD:LSLEEP` window.
  - A computer in standby sends no USB frames, which most boards cannot tell from a pulled cable: they light-sleep.
    When it comes back, Windows may have stopped reading the port, though the chip is awake and takes every command.
    `UsbHostReturn` (`lib/hal/UsbHostReturn.h`) then takes the pull-up off for 50 ms, unless the host reads. On a build
    without it, plug the cable in again, or on a dev build write `CMD:LSLEEP:1:20` although nothing answers, close the
    port and wait 5 s. Do not run `esptool` on such a port: it still resets the chip into the ROM loader but gets no
    answer, and the reader stays frozen until its next reset (Murphy M3, 2026-12-25).
    Seen on the Murphy M3 and the X3 after standbys of 5 to 6 minutes with the port held open; one of 23 s did no harm.
    With `UsbHostReturn` the Murphy left the bus 1 s after the computer woke, was back within a second, and answered.

- A `platformio.local.ini` (gitignored, loaded through `extra_configs`) whose env builds on
  `${base.build_flags}` selects no device. `BoardConfig.h` then reports "no device selected" and
  "all selected devices must share one MCU family" together, which looks like a submodule or
  toolchain problem. Build on `${c3.build_flags}` or a board section instead.
- The MCU-family `#error` fires in the first SDK translation unit, so a misconfigured env fails
  with an SDK error rather than a configuration error.
- `pio run ... | tail` reports `tail`'s exit code. Search the output for `SUCCESS` or `FAILED`.
- Judge flash use by the `Flash:` line of a real build, not by text size. Shared additions are
  charged against the C3, which has the fullest image.
- Bump the SDK submodule in its own commit, with its own `default` build. After an SDK pull,
  restart any build in progress; it would mix old and new headers.
- `BoardProfile` is initialised positionally. The fork's own field, `panelFadesInSunlight`, is kept
  last, so a field upstream appends goes before it and the profiles that set it need a placeholder
  for the new field. Without one, the X3/X4 `true` brace-elides into the new field with no
  diagnostic. `static_assert`s after the Xteink profiles in `BoardConfig.h` fail the build on that
  drift; keep them when merging upstream.
- On a new board, make serial logging work first. Without a log every other fault is guesswork.
  The earliest boot lines are printed before the USB serial port comes back after a reset, so a
  capture over the device's own USB misses them; use a UART adapter for those.
- Deep-sleep wake polarity follows `HalGPIO::powerPinActiveHigh()` on both wake paths in
  `HalPowerManager::enterDeepSleep()` (`ESP_EXT1_WAKEUP_ANY_HIGH` / `ESP_EXT1_WAKEUP_ANY_LOW` on
  `SOC_PM_SUPPORT_EXT1_WAKEUP` targets, and `ESP_GPIO_WAKEUP_GPIO_HIGH` / `ESP_GPIO_WAKEUP_GPIO_LOW`
  on `SOC_GPIO_SUPPORT_DEEPSLEEP_WAKEUP` targets), matching light sleep's `input.powerActiveHigh`.
  Every shipped board except the EEGO A4 has an active-low power key; the EEGO A4's
  power key idles low behind an external pull-down and wakes on high.
- Keep a known-good upstream build at hand. Flashing `upstream/develop` on the same board as a
  control turns a guess into a comparison; it settled the X4 Pro's dual-core crash.
- A panel smaller than a layout assumes gets wrong pixels, not corruption (checked by reading for the
  Murphy M3's 240x416, 2026-11-03). The drawing primitives clamp or bounds-check (`fillPhysicalHSpanByte`,
  `drawPixel`, the glyph blits, `blitImage`, `copyRegionToBuffer` and `copyBufferToRegion`); framebuffer and BW chunk
  sizes come from the profile (`MAX_FRAMEBUFFER_BYTES`), and no static array in `src/` or `lib/` is sized by a panel
  constant. The image caps in `PngToBmpConverter` and `JpegToBmpConverter` count source pixels, and the 480x800 in
  `XtcTypes.h` are parser defaults only.
- A compact panel (the Murphy M3's 240x416) is a build-time switch, `PanelMetrics::COMPACT`
  (`src/components/themes/PanelMetrics.h`): `forPanel()` in `BaseTheme.h` caps every theme's metric table, and a
  layout sized outside the tables asks `PanelMetrics::capped()` or `isShort()`. A runtime scale would miss the places
  that read the tables as constexpr; `BoardProfile.uiScale` has no consumer (nothing calls `HalCapabilities::uiScale()`).
  The layouts still wrong there are in [future work](../future_work/murphy-small-screen.md).
- On the Murphy these layouts stay as they are, by choice: Gesture Actions Overview scales its zones, but a cell label
  gets about a third of a roughly 150 px frame and is clipped; the reader's truncated-section hint (in
  `EpubReaderActivity::renderContents`) fits, though its numbers were tuned for a larger line height; a user's sleep BMP made for 480x800 is scaled, so a dithered 1-bit picture is resampled
  (`SleepActivity::renderCustomSleepScreen`). `GfxRenderer::drawIcon` transforms for portrait only, so an icon drawn
  in landscape lands off the panel and is dropped, on every board; no landscape screen draws one today.
- FreeInkUI sizes list rows by its target's `hasTouch`, which `makeUiTarget` (`src/components/UiAppHelpers.h`) leaves
  false on every board, touch or not: 28 px rows with no gap, about 8 rows of Settings on the Murphy. Passing true
  applies `listTouchMinRowHeight` (56) and `listTouchRowGap` (6) from the SDK's `FreeInkUICore.h`, which leaves 3 rows;
  `uiThemeTokens()` would then have to override those tokens.
- On a board far from the one the code was written for, a fix that changes nothing visible may
  have uncovered the next fault. The T5S3's anti-aliasing problems came in three layers, each
  visible only once the one above was fixed.

## Verifying a board change

```sh
pio run -e default       # X3 and X4, the regression gate
pio run -e x4pro
pio run -e lilygo_t5s3
pio run -e murphy
pio run -e picco
pio run -e x4c
pio run -e eego_a4
pio run -e sticky        # experimental
```

CI builds all eight envs (`.github/workflows/ci.yml`).

- A change meant for the S3 boards only, or a new capability predicate, should leave the
  `default` build byte-identical. Compare its `RAM:` and `Flash:` lines with and without the
  change.
- Run the host tests ([Testing and Debugging](./testing-debugging.md#host-tests)). The touch
  geometry suites are listed in
  [Touch Architecture](./touch-architecture.md#how-screens-receive-touch).
- A wrong pin is a black screen, not a compile error. After changing how a C3 board sources pins,
  flash an X3 or X4 and check that it boots to Home, the SD card mounts and a book opens, the
  battery reading is sane (gauge over I2C on the X3, ADC on the X4), and Settings shows the same
  entries as before (tilt and auto-rotate only on the X3).
- Flash every board whose behaviour changed. Builds and host tests cannot see what a screen shows
  or what a thumb can reach.

## Upstream references

- SDK board notes, in our SDK fork:
  [X4 Pro](https://github.com/jpirnay/freeink-sdk/blob/witchhunt/docs/xteink-x4pro-support.md)
  and [LilyGo T5S3](https://github.com/jpirnay/freeink-sdk/blob/witchhunt/docs/lilygo-t5s3-support.md). The Picco has
  no SDK note; its evidence is in the comments on `PICCO` in `BoardConfig.h`.
- BOOX Picco in CrossPoint: [PR #3947](https://github.com/crosspoint-reader/crosspoint-reader/pull/3947) and the
  slide-switch follow-up #4234.
- Board profiles: `libs/hardware/BoardConfig/include/BoardConfig.h` in the SDK.
- LilyGo T5S3 vendor repository,
  [`Xinyuan-LilyGO/T5S3-4.7-e-paper-PRO`](https://github.com/Xinyuan-LilyGO/T5S3-4.7-e-paper-PRO).
  The pin map is
  [`docs/pinmap.md`](https://github.com/Xinyuan-LilyGO/T5S3-4.7-e-paper-PRO/blob/main/docs/pinmap.md),
  compiled from the schematic under `hardware/`. Where the vendor README and the schematic
  disagree (the README names a PCF85063 RTC; the board carries a PCF8563TS), trust the schematic.
