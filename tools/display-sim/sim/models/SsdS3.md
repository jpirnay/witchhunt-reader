# Solomon controllers on the S3 boards other than the Picco: evidence notes

Boards: `sim/boards/SsdS3.h`. Models: `sim/models/Ssd1677Model.h` (unchanged, used as it is) and
`sim/models/Ssd2677Model.h` (new). Runs: `sim/smoke_ssds3.cpp`.

Paths are relative to `freeink-sdk/libs/display/FreeInkDisplay/src/` unless they start with `lib/`, `src/`
(the app) or `BoardConfig.h` (`freeink-sdk/libs/hardware/BoardConfig/include/`). Sheet pages are the sheets' own
footers: `P n/47` is `docs/vendor/ssd1677.pdf`, `P n/35` is `docs/vendor/SSD2677.pdf`.

None of the three boards is on the bench. X4 Classic and Sticky are experimental and have never run here. The X4
Pro profile is marked hardware-confirmed upstream (BoardConfig.h:2270-2275), but no X4 Pro is among the devices at
hand. Every statement below about what the glass does comes from the driver's stream and the model's rules, not
from a device.

## Board ids

| id | flavour | driver | model |
|---|---|---|---|
| `x4pro-ssd1677-pp-on`, `x4pro-ssd1677-pp-off` | x4pro | Ssd1677Driver, default config | Ssd1677Model |
| `x4c-ssd1677-pp-on`, `x4c-ssd1677-pp-off` | x4c | Ssd1677Driver, default config | Ssd1677Model |
| `sticky-ssd1677-pp-on`, `sticky-ssd1677-pp-off` | sticky | Ssd1677Driver, ssd1677StickyTextConfig | Ssd1677Model |
| `sticky-ssd2677` | sticky, with `SIM_STICKY=ssd2677` | Ssd2677Driver | Ssd2677Model, rows bottom-up |

`stickyHasSsd2677()` caches its answer in a function-local static (driver/Ssd1677Driver.cpp:256), so one process
is one Sticky controller. `SIM_STICKY=ssd2677` registers the SSD2677 unit in place of the two SSD1677 ones;
`smoke_ssds3.cpp` runs itself a second time with it set. A run of `boards/All.h` on the sticky flavour sees the
SSD1677 units unless the variable is set.

## SSD1677 on X4 Pro, X4 Classic and Sticky

The parent's `Ssd1677Model` needed no change. What the driver sends on these boards, and how the model reads it:

| command | meaning for the model | driver | sheet |
|---|---|---|---|
| 0x11, 0x44, 0x45, 0x4E, 0x4F | RAM window, Y counted down from H-1 | driver/Ssd1677Driver.cpp:568-604 | P 25/47, P 33-34/47 |
| 0x24, 0x26 | B/W and RED plane writes | :606-619 | P 26/47 |
| 0x21 = 0x40 | RED bypassed as 0 for HALF and FULL | :629-630 | P 27/47 |
| 0x21 = 0x00 | both planes as written, for FAST and gray | :629-630, :1275-1276 | P 27/47 |
| 0x22 = 0xF7, then 0x20 | FULL: load OTP LUT, display mode 1 | default config :97, Sticky :143; :709-712 | P 28/47 |
| 0x22 = 0xD7 | HALF on X4 Pro and X4 Classic: mode 1 at the forced 0x1A temperature | :99, :705-708 | P 28/47 |
| 0x22 = 0xFC | FAST on X4 Pro and X4 Classic: load OTP LUT, display mode 2 | :98 | P 28/47 |
| 0x22 = 0xFF | FAST on the Sticky: the same bits plus the two power-down bits | :144 | P 28/47 |
| 0x32, then 0x22 = 0xCC | gray: the LUT register as written, no OTP reload | :1473 (loadLut), :775-784 | P 29/47, Table 6-5 P 15/47 |
| 0x37, 0x2D | not sent: enableRamPingPong returns unless Board::XteinkX4 in a FREEINK_DEVICE_X4 build | :1504-1506 | P 30/47, P 32/47 |

What the stream showed (`build/ssds3_*.log`):

- HALF on the Sticky is its FULL: `halfSeqOverride` is 0 (:145), so 0x22 = 0xF7.
- The overlay gray pass loads `lut_grayscale` (X4 Pro, X4 Classic) or `lut_grayscale_sticky` (Sticky). The model
  reads its rows as none / dark tone / light tone / light tone.
- Inversion: the facade's first push after `setInverted()` goes out as a clean refresh on every board (two
  promoted pushes in run 1).
- `cleanupGrayscaleBuffers(bw)` writes RED := bw (:1456-1457). On these boards the next FAST carries the facade's
  secondary as `prev` and rewrites RED from it (:1058-1063), so a wrong `bw` alone does not reach a refresh
  (run 2a: no C1, no C2). `cleanupGrayscaleBuffers(nullptr)` writes nothing and leaves `_inGrayscaleMode` set, so
  the next FAST is promoted to a clean (:1009-1014; run 2b).
- After `borrowSecondaryBuffer()` / `returnSecondaryBuffer()` on the facade (the arena-failure fallback), the
  facade seeds the secondary from the write buffer and arms the next FAST to pass no `prev`
  (FreeInkDisplay.cpp:682-697). The gray pass's `cleanupGrayscaleWithPreviousBuffer()` then hands that seeded
  buffer to the driver as the baseline (FreeInkDisplay.cpp:1516-1519), the driver writes it to RED, and the next
  FAST diffs against it: C2 and C1 on both ping-pong variants (run 3). Without the gray pass (run 3n) the
  ping-pong-on board is clean and the ping-pong-off board is not: with `prev` given the driver does no
  post-refresh sync (:1073-1078), so RED still holds the page before the one on the glass.

### Text AA on the panel (`_textAa`, `kX4ProTextSsd1677`, `lut_sticky_text`)

`begin()` allocates `_textAa` and, on X4 Pro and X4 Classic, sets `setHoldGray(true)` (:452-456). The pass starts
only in `beginGrayscale(Overlay)` with the reader's refresh flag set (:1165-1168). The app reaches
`beginGrayscale` only through `displayGrayscaleBase(GrayscaleMode::Absolute, ...)` (lib/hal/HalDisplay.cpp:719).
No app call site passes Overlay. The reader's gray pass copies its planes without a base call, so it takes the
plain overlay path above even while `ReaderRefreshScope` (src/activities/reader/ReaderUtils.h:94-95) has the flag
set and `grayscaleCapabilities(Overlay)` answers a combined base (driver/Ssd1677Driver.h:144-146). Run 4 shows the
same stream with the flag on.

Run 5 drives the text pass by hand. The stream: B/W := `_textAa.high()`, RED := `_textAa.low()`, the text LUT, 0x21
= 0x00, 0x22 = 0xCC (:1264-1278). The model reads the X4 Pro table as row 0 black, row 1 no drive (the silenced
hold row, :1272), row 2 tone, row 3 white, and the Sticky table the same with a light nudge on row 1. The glass
after the pass matches the page. `cleanupGrayscaleBuffers(another page)` then writes no plane (:1443-1447): the
argument is ignored there. The pages pushed after it in run 5 show C2 and C1, but the run follows no app protocol
(the facade's secondary is not the text page), so those are not findings.

## SSD2677 on the newer Sticky

| command | meaning for the model | driver | sheet |
|---|---|---|---|
| 0x00 {0x2F, 0x0E} | PSR; B[7] LUT_EN = 0: LUT from OTP at reset. Marks the return to an OTP waveform | driver/Ssd2677Driver.cpp:46-57, :147-172 | P 15-16/35 |
| 0xE0 0x12 | TSFIX = 1: temperature from TS_SET | :183-184 | P 14/35 |
| 0xE6 code | forced temperature: 0xEE full, 0x19 fast, 0xFA gray image | :65-67, :185-186 | P 26/35 |
| 0xA5 | ends the latch | :187 | not in the sheet's command table (P 13-14/35) |
| 0x10 | frame data, 2 bits a pixel; high bit = the driver's old plane, low bit = new; rows bottom to top | :94-104, :310-334 | P 20/35 |
| 0x20 (535 bytes) | waveform tables; replaces the OTP waveform for the next refresh | :411-415; lut/Ssd2677Luts.h:7-24 | P 13/35 names the register only |
| 0x12 | runs the waveform | :396-409 | P 20/35 |
| 0x04, 0x02, 0x07, 0x06, 0xE7, 0x30, 0x50, 0x61, 0x62, 0x65, 0xE9 | power, timing, resolution: not modelled | :46-57 | P 13-14/35 |

The reset before the init table is a GPIO pulse (:149-157) and does not appear on the bus; the model takes the PSR
write that follows it as the mark.

What the stream showed:

- Every B/W frame sends both planes (:246). The old plane is the driver's own `_old`, never the host's `prev`
  (:221) and never controller RAM left from an earlier frame.
- FULL and HALF latch 0xEE and send old == new; FAST latches 0x19 and sends `_old` against the frame (:244-247).
- The overlay gray pass re-runs the init table, sends the masks (dark pixels as code 01, light as 10) and runs
  the uploaded `lut_picco_se0400_gray` (:541-551, :790-797). The model reads its tables as: 00 and 11 no drive,
  01 and 10 light tone.
- `cleanupGrayscaleBuffers(bw)` sends nothing unless a text pass is pending (:847-855). Runs 2a, 2b and 3 are
  free of C1 and C2: neither a wrong `bw` nor a scribbled secondary reaches this controller.
- Asynchronous pushes run blocking: `supportsAsyncDisplay()` is false on the Sticky (:213).
- The gray pixels of an overlay pass are ink in `_old`. A later FAST drives them only where the new page is
  white, so the others stay on their tone until a clean refresh (C5). The Sticky does not flag them as the Picco
  does (`_grayMaskReady`, :552-556), and the `_old |= ~fb` preparation sits in the Overlay base call the app does
  not make (:508-514).

## Assumptions

| id | assumption | evidence | shortest device check | unit |
|---|---|---|---|---|
| A-SSDS3-1 | X4 Pro, X4 Classic and Sticky SSD1677 panels follow A-SSD-1: OTP mode 1 (0xF7, 0xD7) drives every pixel, mode 2 (0xFC, 0xFF) only pixels whose RED and B/W bits differ | config comments (driver/Ssd1677Driver.cpp:83-91, :131-138); the X4 test record (:1498-1503) is for another board | Serial lab frame: RED := frame A, B/W := frame B, send the board's FAST; pixels equal in both planes must not flash. Repeat with FULL | one unit of each board |
| A-SSDS3-2 | RAM ping-pong on these panels is unknown; both states are registered | the driver neither reads 0x2D nor writes 0x37 here (:1504-1506) | Read 0x2D (11 bytes) on the unit and look at byte 6 bit 6, or: FAST A, lend the secondary, FAST B, FAST C and look for A under C | one unit of each board with an SSD1677 |
| A-SSDS3-3 | Sticky SSD2677 OTP waveforms: 0xEE drives every pixel to its low bit; 0x19 drives only codes 01 and 10; 0xFA is the four-level image waveform | driver comments recording stock behaviour (driver/Ssd2677Driver.cpp:238-241, :65-67); the sheet cannot say | Send a frame with old := checkerboard, new := white under 0x19 and under 0xEE; under 0x19 only the checkerboard's black cells may move | a Sticky with the SSD2677 |
| A-SSDS3-4 | A 0x20 table's result follows from its frames: a last same-way run of 10 or more reaches black or white, a shorter one leaves a tone, a short push toward the end a pixel rests at holds it | the tables in lut/Ssd2677Luts.h: full swings are 15 to 24 frames, the mode-3 drive is 10, tones and holds 1 to 4 | Photograph a gray-ramp page after the overlay pass and after a text pass | a Sticky with the SSD2677, or a Picco SE0400 for the same tables |
| A-SSDS3-5 | An uploaded 0x20 LUT runs on the next 0x12 although PSR LUT_EN = 0; the init table after a reset brings the OTP waveform back | the driver's own sequence (:790-797, :182) and Ssd2677Luts.h:25-27 (counter encoding measured on a Sticky SSD2677 by SolarOS) | Run the overlay pass on a black page: the masked pixels must lighten and nothing else move | a Sticky with the SSD2677 |
| A-SSDS3-6 | The Sticky's SSD2677 answers 0x70 with 0x07 and idles BUSY high; the SSD1677 does neither | driver/Ssd1677Driver.cpp:246-262 | The boot log line "Sticky CMD 0x70 reply" (:273-276) | one Sticky of each kind |
| A-SSDS3-7 | The Sticky's SSD2677 panel takes rows bottom to top; nothing in PSR says so (0x2F is the reset value, UD = 1) | driver/Ssd2677Driver.cpp:316-319 | Any page: upside-down text means the model's row order is the wrong one | a Sticky with the SSD2677 |

## What the model does not cover

- Temperature: OTP waveform choice below 15 C (the driver's own note at :67), and the SSD1677 0x1A/0x18 writes.
- Border waveform (0x3C), booster, voltages, VCOM, power sequences, deep sleep, BUSY timing. A refresh is instant.
- Ghost strength. A pixel is black, white or "on a tone"; two tones are not told apart, and a partly driven
  pixel is not a third state.
- The SSD2677 old plane the Picco builds with `_old |= ~fb` (driver/Ssd2677Driver.cpp:288-290): the model would
  report it as C2 by design. The Sticky never sends it from an app call site.
- A 0xA5 latch right after a 0x20 upload with no reset between: the model warns and takes the OTP waveform. The
  driver never sends it (`LATCH_REINIT`, :73, :796).
- The absolute gray image paths (sleep covers, BMP viewer): Ssd1677Driver's factory LUT and the SSD2677's 0xFA
  waveform decode, but no run here checks them.
- `displayWindow`: decoded on the SSD1677 (run 6), but `GfxRenderer::displayWindow` has no caller in `src/`. On a
  ping-pong-off SSD1677 the window refresh reports C2 with the glass right: RED outside the window holds the frame
  before, and the whole-panel refresh re-drives pixels that already show their value. Ssd2677Driver has no window
  path of its own; the facade's call ends in a whole-frame FAST.
