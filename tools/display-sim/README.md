# Display simulator, all panels

A host program that runs the real `FreeInkDisplay` facade and the real panel drivers of the SDK against a model of
each e-paper controller, replays what the app does to the display, and checks the glass after every call.

## What it is for

Ghosting from a wrong refresh baseline is hard to find on a device. It needs the right board, the right ping-pong state,
the right order of lends and gray passes, and a camera. #1067 took a field report, three test builds and photos to pin
down. The simulator turns that into a host run of a few minutes over every panel our boards reach:

- **Before changing the display protocol:** the SDK facade (`FreeInkDisplay.cpp`), a panel driver, the HAL's lend,
  release and seed calls (`lib/hal/HalDisplay.cpp`), or an app site that lends the secondary framebuffer, syncs the
  write buffer or seeds RED. Run the matrix against the SDK you change and against the app's pin, and compare.
- **To reproduce a ghost.** A shrunk failing sequence replays with `--replay` and prints every refresh as the
  controller saw it.
- **To check a step of the refactor** in
  [docs/future_work/display-buffer-refactor.md](../../docs/future_work/display-buffer-refactor.md): each step has an
  app variant here, and the A3a acceptance rows are built in.

What it cannot tell: anything about waveform quality, gray levels, temperature, timing or power. A model knows black,
white and "on a tone", and which plane a controller diffs against. Every verdict rests on the controller models and
their assumptions (below); the device checks that would confirm them are listed in the handover.

## How to run

Needs Python 3 and a C++17 compiler (`c++`, or `CXX=...`; the runs of record used MSYS2 g++ 16 on Windows). The SDK
must be checked out (`git submodule update --init freeink-sdk`), or named with `--sdk`.

The panel models, the boards, the stubs and the building are the SDK's display simulator's ([freeink-sdk/libs/display/FreeInkDisplay/test/host/sim](../../freeink-sdk/libs/display/FreeInkDisplay/test/host/sim), from
freeink-sdk #47), read from the submodule whatever `--sdk` names, so every tree is judged by the same models. This folder
holds what is the app's: the harness that restates `HalDisplay`'s and `GfxRenderer`'s calls, the app variants, the A3a
rows and the smoke runs. A model change goes to the SDK; to run one before it lands, check its branch out in the
submodule.

```
python tools/display-sim/run_all.py                         # the matrix against the submodule: results/summary.txt
python tools/display-sim/run_all.py --sdk pin=freeink-sdk --sdk mine=../freeink-sdk-branch   # compare two SDKs
python tools/display-sim/run_all.py --walks 0 --no-single   # hand cases and A3a rows only: 80 s from a fresh build
python tools/display-sim/run_all.py --power-down            # the walks with Sunlight Fading Fix on
python tools/display-sim/run_all.py --summary-only          # tabulate results/ again

python tools/display-sim/run_sim.py --flavour c3 -- --board pp-off --app A2 --walks 0
python tools/display-sim/run_sim.py --flavour c3 -- --board pp-off --app pre-A0 --trace L1-gray --walks 0
python tools/display-sim/run_sim.py --flavour c3 -- --board pp-off --app A0+A1 --replay PageFast,RenderedPage
python tools/display-sim/run_sim.py --flavour lilygo_lgfx --test tools/display-sim/sim/smoke_t5s3.cpp
```

`run_all.py` runs every flavour, dual-buffer and with `EINK_DISPLAY_SINGLE_BUFFER_MODE`, every app variant, the hand
cases, the A3a rows and 200 random walks of 14 operations per board (seed 1067). With five jobs a tree takes about
ten minutes. Its `--sdk` takes `TAG=PATH`; the tag names the build folder and the results. A run deletes only the
results of the tags it runs. A flavour whose driver a tree does not have is left out with a line that says so: an SDK
from before SQUID has no `lilygo`.

`run_sim.py` builds one flavour (several with commas) and runs it; arguments after `--` go to the simulator:

| Flag | Meaning |
|---|---|
| `--board SUBSTR` | only boards whose id contains it |
| `--app NAME` | one app variant (`pre-A0`, `A0+A1`, `A2`, `A3a`, `A7`, `A3`, `target`) |
| `--walks N`, `--len L`, `--seed S` | random walks (`--walks 0`: none) |
| `--no-cases` | skip the hand cases and the A3a rows |
| `--power-down` | every walk starts with `PowerDownOn`: Sunlight Fading Fix's power-down after every refresh |
| `--trace CASE` | print every refresh of one hand case (`L1-gray`, ...) or A3a row (`a3a-a`, `a3a-b`, `a3a-a-ref`, `a3a-lend`, `a3a-bb`, `a3a-img`, `a3a-bbt`) |
| `--replay Op[:arg],Op,...` | run one sequence and trace it; a shrunk sequence from the summary pastes in with ` > ` replaced by `,` |

Per-process choices: `SIM_STICKY=ssd2677` (the Sticky's driver caches its probe; `run_all.py` runs both),
`SIM_PICCO_PROBE=yrd|depg|opm|se` (which panel the Picco driver's probe sees; all four boards run either way),
`SIM_T5S3_TEMP_C` (the T5S3's waveform bank with LovyanGFX; default 25).

Build folders go to `build/<tag>/` (ignored by git). The SDK's files are copied there and copied again when they
change.

## The app variants

The app's call sequences, one variant per step of the refactor. A variant that needs an SDK call the tree lacks is
left out of that build: `lendScratch()` came with freeink-sdk #27, `restoreDisplayedFrame()` with S6 (freeink-sdk
#32).

| Variant | App | Needs |
|---|---|---|
| `pre-A0` | master before #1077: bare lends at `armBuildPageGray` and Book Search | any SDK |
| `A0+A1` | #1077 and #1078: seed RED and sync the write buffer before those two lends | any SDK |
| `A2` | #1083: the two lends keep the page (`ScratchLend(PageStaysOnGlass)`) and end `Unknown`; the page prewarm lends `FrameBeingDrawn` after the clear | `lendScratch()` |
| `A3a` | branch `perf/reader-keep-lend`: the two lends end `DisplayedFrame`; the prewarm keeps the page and clears after | `lendScratch()` |
| `A7` | #1113: A3a's lends; an overlay takes `restoreDisplayedFrame()`, and where it says no draws over the write buffer as it stands, flagged where that is not the frame on the glass | `lendScratch()`, `restoreDisplayedFrame()` |
| `A3` | branch `refactor/reader-lends-scratchlend`: A7, and the reader's lends that draw nothing keep the page unless a pre-render waits in the write buffer (`quietLendKeeps`); the picture warm writes the caches alone and keeps the page; Background-B lends through `lendScratch()` and comes back as the frame on the glass unless a build-through drew pages | `lendScratch()`, `restoreDisplayedFrame()` |
| `target` | the end state (A3 to A7): every lend states what it keeps, no seed, sync or fast-diff call from the app; overlays ask `restoreDisplayedFrame()` where the SDK has it | `lendScratch()` |

A new step of the refactor gets a variant: add it to `App` in `sim/Sim.h` and give each operation in `sim/Ops.h` the
calls that step makes.

## Layout

| Path | What |
|---|---|
| `run_sim.py` | builds one executable per flavour with the SDK simulator's own `run_sim.py`, which knows each env's `-D` set, drivers and stubs, and puts `sim/` here in front of the SDK's |
| `run_all.py` | the matrix and the summary |
| `sim/Sim.h` | the harness: `HalDisplay`'s and `GfxRenderer`'s calls restated, the app variants, and the checker. First on the include path, so the SDK's boards take it in place of the SDK's own `Sim.h` |
| `sim/Ops.h` | the operations, the walk executor, the shrinker |
| `sim/DarkPicture.h` | the hand cases `picture` and `dark-picture`: a page with a picture and its gray pass, in normal polarity and in Dark Mode |
| `sim/main.cpp` | hand cases, A3a rows, walks, replay |
| `sim/smoke*.cpp` | per-family smoke runs the models were validated with (`--test`) |

From the SDK's simulator ([freeink-sdk/libs/display/FreeInkDisplay/test/host/sim](../../freeink-sdk/libs/display/FreeInkDisplay/test/host/sim)):

| Path there | What |
|---|---|
| `stubs/` | Arduino, SPI, FreeRTOS, BoardConfig, the recording `EpdBus`, and for the T5S3 what stands in for LovyanGFX and for what is under SQUID's display object |
| `Model.h` | `PanelModel` (the glass, refresh events, named assumptions), `Board`, the registry |
| `models/*.h`, `models/*.md` | one model per controller family and its evidence notes |
| `boards/*.h` | one board per panel constellation: profile, driver singleton, model |
| `KeptBuffers.h` | the buffers each driver keeps for life, freed before a board rebuilds its driver |

A flavour is one firmware env's compile of the library:

| Flavour (env) | Boards | Driver | Lends take |
|---|---|---|---|
| `c3` (`default`) | `x4-ssd1677-pp-otp`, `-pp-set`, `-pp-off`, `-pp-unread` | Ssd1677 | the secondary framebuffer |
| | `x4-uc8179`, `x4-uc8279` | Uc8179, Uc8279X4 | the secondary framebuffer |
| | `x3-uc8253`, `x3-uc8279` | Uc8253X3, Uc8279 | the secondary framebuffer |
| `x4pro` | `x4pro-ssd1677-pp-on/-off`, `x4pro-uc8179`, `x4pro-uc8279` | as the X4 | the PSRAM arena |
| `x4c` | `x4c-ssd1677-pp-on/-off`, `x4c-uc8179`, `x4c-uc8279` | as the X4 | the PSRAM arena |
| `picco` | `picco-se0400nqw47`, `picco-yrd0426`, `-depg0397`, `-opm040b3` | Ssd2677; Ssd1677 | the PSRAM arena |
| `sticky` | `sticky-ssd1677-pp-on/-off`, `sticky-ssd2677` | Ssd1677, Ssd2677 | the PSRAM arena |
| `murphy` | `murphy-uc8253` | Uc8253Murphy | the PSRAM arena |
| `eego_a4` | `eego-a4-uc8279c` | Uc8279cA4 | the PSRAM arena |
| `lilygo` (`lilygo_t5s3`) | `t5s3-squid` | Squid over squid's display object | the PSRAM arena |
| `lilygo_lgfx` (`lilygo_t5s3_lgfx`, the comparison build) | `t5s3-lgfx` | LgfxEpd over Panel_EPD | the PSRAM arena |

With SQUID the chip draws on the panel itself, in a task of its own. The simulator runs the real driver and squid's real
display object, and that task goes on while the app's calls come in. The drawing engine, the scan and the power supply
under them are stood in for; squid's own tests, with a simulated panel, are in `freeink-sdk/libs/display/squid/test`.

The four X4 SSD1677 boards are the four answers the option register can give `Ssd1677Driver::enableRamPingPong()`:
the bit set in OTP; clear and the write takes; clear and the write does not take; the register unreadable. Where a
driver never reads the register (X4 Pro, X4 Classic, Sticky), both states are boards.

A register read first feeds the model every write the driver has sent (`Sim::feedPending()`), as on the device. Until
2026-12-12 the model got the writes only at the end of each facade call, so `enableRamPingPong()`'s check after its
`0x37` write, inside `begin()`, read the bit still clear: on `pp-set` the driver ran as if the write had failed while
the model swapped its planes. On the `witchhunt` tip `d4fac965` no row changed with the fix; the older trees under
"Results of record" were not run again. A driver that acts on the read-back (the kept plane,
`FastBaseline::OldPlaneKept`) does see it.

The models read `BoardConfig::ACTIVE` through the SDK simulator's `stubs/BoardConfig.h`, not the real header, because
the real one fixes the board at compile time. That stub is the one file that has to follow the SDK's `BoardConfig.h`
by hand.

## The checker

Run by `Sim::settle()` after every facade call. "Hard" is C1 to C4 and Chip; the invariants are the handover's.

| | Checked | When |
|---|---|---|
| C1 Glass | the glass is the frame the host pushed; under Dark Mode, its complement | after every push, gray pass, one-pass frame |
| C2 Baseline (I1) | the plane the controller diffs against equals the glass | at every differential refresh |
| C3 Overlay base (I4) | the write buffer equals the frame on the glass | after `syncWriteBufferFromDisplayed()` copied the secondary; after `restoreDisplayedFrame()` said yes |
| C4 Record (I5) | `displayedFrame()`, when not null, is the frame on the glass | after every call |
| C5 Gray left (soft) | no pixel rests on a gray tone | after a B/W push; reported, never a failure |
| Chip | nothing is drawn into an image that a refresh still reads, or scanned with the supplies off; `panelNeedsChip()`, which light sleep asks, says yes until the panel is off and its task idle; the edges driven are those of the background shown | after every call, where the chip drives the panel (the T5S3 with SQUID) |

C1 and C2 leave out pixels on a gray tone: a tone equals no B/W plane. C5 fires after every AA pass followed by a FAST
on the SSD1677 and the X3, by design of those waveforms (the next page's differential refresh moves only what
changes), so it is soft. Each family's notes record a checker self-test (a wrong old plane fed behind the driver's
back raises C2 and C1), so a zero is not blindness.

## The operations

`sim/Ops.h`. Each restates one app call site and names it. A walk draws operations at random from the ones the board
supports; a board without a feature skips its operation in the hand cases.

| Operation | App site |
|---|---|
| `PageFast`, `PageHalf`, `PageFull` | a draw and `displayBuffer` |
| `PageFastAsync`, `PageFastDeferred` | `triggerDisplayAsync`, finished at once or by the next operation |
| `RenderedPage` | the reader's rendered page: the prewarm lend and the clear (in the variant's order), draw, async FAST |
| `GrayPass`, `GrayAbortLsb`, `GrayAbortMsb` | `GfxRenderer::renderGrayscalePlanesSequential`, `abandonGrayscalePass` |
| `GrayOverFrame` | `GfxRenderer::renderGrayscalePlanesOverFrame` |
| `OnePassPage` | the reader's composed one-pass text; two passes where the mask is refused |
| `GrayFramePage` | the single-push gray page |
| `Overlay` | sync the write buffer from the displayed frame (or `restoreDisplayedFrame()`), a box, FAST |
| `LendBuildPageGray` | `EpubReaderActivity::armBuildPageGray`'s lend (A0's site) |
| `LendSearchStep` | `BookSearchActivity`'s chapter-parse lend (A1's site) |
| `LendScreen` | sync, seed, borrow, pushes while lent, return: Home, the file browser and the other hand-rolled screens |
| `GlyphLendPage` | the glyph-miss lend (`SdCardFontSystem`), returned before the push |
| `ReleaseSession` | seed, release, pushes, realloc (`NetworkMemoryTrim`) |
| `LendDuringRefresh` | first-open indexing while the popup paints (`ReaderActivity`) |
| `StandingLend` | Bluetooth's standing lend (`BleRadio`) |
| `SeedRed`, `InvertToggle` | `syncRedRamFromFrameBuffer`; Dark Mode on or off and the redraw |
| `ReaderLend` | a reader lend that draws nothing (star parse, image lane, note capture); an odd argument stages a pre-render first and shows it after |
| `BackgroundBorrow` | Background-B's borrow, quiet or with a build-through where `BuildThroughGate::mayBegin` lets it; a build-through draws none, one or two pages |
| `ImagePage` | `RenderedPage` with the picture warm's lend before the prewarm (`EpubReaderActivity::renderContents`) |
| `PowerDownOn` | Sunlight Fading Fix on: every later refresh asks for `turnOff`. Not drawn by the walks, so the walks of record stay as they are; `--power-down` starts every walk with it |
| `RestedFrame`, `RestedPage` | the full sync of an X3 at rest after heavy use (`refreshRestedPanel()` in `main.cpp`), on a menu and on a reader's page. In hand cases only |
| `QuietRelease` | Background-B's second try: the second buffer released behind a page that stays (`beginBackgroundRelease`, `endBackgroundBorrow`). In hand cases only |
| `IdlePowerOff` | the device idles until the panel is off (`powerOffPanelWhenIdle()` in `main.cpp`). With SQUID only, as the next two |
| `TurnPowered` | the panel powered when a turn's button goes down (`ReaderUtils::powerPanelForTurn`), then `RenderedPage`, or nothing: the last page |
| `LostScan` | a page whose scan breaks off on the way; the driver tries it again by itself |
| `PictureGray` | a page with a book's picture in gray: the page FAST, then the deferred gray pass with the picture's 4-level cache in it (`EpubReaderActivity::renderContents`, `runDeferredGrayscalePass`). In hand cases only |

The hand cases are L1 to L4 of the handover, in their variants, eleven controls, `picture-turn` and `picture-overlay`
(gray on the white dots of a dithered picture, with no HALF after it), `fade-menu` and `fade-lend` (#1115: a power-down
after every refresh), `rest-menu`, `rest-page` and `rest-onepass` (#1180: the full sync at rest), and `picture` and
`dark-picture`, 30 in all; the results of record before 2026-12-15 have 17, those before 2026-12-26 have 19. The T5S3
with SQUID has four more: `chip-idle`, `chip-idle-gray`, `chip-turn` and `chip-lost-scan`.

`picture` and `dark-picture` are no sequences of operations (`sim/DarkPicture.h`). Each shows one page with a picture of
four random tones and its gray pass, then two FASTs, a HALF and the switch of polarity, under the checker. In
`dark-picture` the output is inverted, the picture is drawn inverted into it, and the two devices are compared: the
picture's black and white, its gray pixels and what the gray pass sends for them have to be the same, and the page
around it the exact inverse with no pixel on a tone. Where the panel takes no gray pass in Dark Mode the picture has to
be the light page's in black and white, before its gray. Each line says which of the two it was, and how many pixels the next FAST leaves on a tone.
Whether a black page flickers while the pass runs, only the panel shows. `--trace picture` prints both.

The A3a rows are `a-ref` (no lend), `a` (the build page's lend, the deferred gray pass, a one-pass turn), `b` (a one-pass turn
whose prewarm lends), and for A3 `lend` (a reader lend that draws nothing), `bb` (Background-B's quiet borrow) and
`img` (row `b` with the picture warm first) and `bbt` (Background-B's borrow with a build-through that ends before
any page is turned), each followed by a one-pass turn. Each row reports whether the facade
still tracks the displayed frame, whether `beginOnePassMask()` accepted, the hard violations, gray left outside the
new page, and popup ink left on the glass.

A failing walk is shrunk greedily (drop operations while the first violation keeps its kind) and reported once per
distinct result with its count.

Output lines start with `BOARD`, `CASE`, `A3A`, `WALK`, `SHRUNK` or `REPLAY` and separate fields with ` | `, so they
can be grepped; `run_all.py` tabulates them in `results/summary.txt`.

## Results of record

2026-12-11, `run_all.py --sdk pin=<da900055> --sdk tip=<d4fac965> --sdk old=<e04f5f6b> --jobs 5`: 54 builds and runs,
all exit 0, 31 minutes. The trees: `old` is the SDK the 2026-12-09 record ran on (#24, the ping-pong fix, before the
refactor); `pin` is master's pin after #1083 (S1 to S3); `tip` is `witchhunt` with S4 and S5. "Walks" counts failing
walks of 200.

| Variant | old | pin | tip |
|---|---|---|---|
| `pre-A0` | L1 on every C3 X4 panel, L2 on every C3 board, L3 on the SSD1677; walks: X4 SSD1677 47 (ping-pong on), 66 (off or unread), X3 UC8253 38, X3 UC8279 33, UC8179 X4 32, UC8279 X4 29 | as old | L2 only, on the 8 C3 boards; walks 24 to 34 |
| `A0+A1` | L4 on the X4 SSD1677 with ping-pong off or unread; walks 14 there | as old | clean |
| `A2` | (needs `lendScratch()`) | clean on all 26 boards | clean |
| `A3a` | (needs `lendScratch()`) | clean on all 26 boards | clean |
| `target` | (needs `lendScratch()`) | X3 UC8279: walks 2 (C2) | X3 UC8279 2, X4 SSD1677 1 in each ping-pong state (C2) |
| single-buffer (`pre-A0`, `A0+A1`) | X4 SSD1677 without ping-pong: walks 13 (C3 X4), 20 (X4 Pro, X4 Classic, Sticky) | as old | clean |

Read across: S1 to S3 change nothing the old app's sequences can see; A2's app sequences are clean on master's pin.
S4 and S5 alone close L1, L3 and L4 (even `pre-A0` keeps only L2, the overlay base, which is the app's to fix) and
the single-buffer finding below.

**A3a rows.** They apply to the five boards whose driver composes one-pass text (the X4 SSD1677 in its four ping-pong
states, the X3 UC8253); the other 21 print `n/a`. On pin and tip, `A3a` and `target` keep the displayed frame and
`beginOnePassMask()` accepts in rows `a` and `b`; `pre-A0`, `A0+A1` and `A2` lose it and go two-pass, as today. No
variant leaves a hard violation in the rows except `pre-A0`'s row `a` on pin: the L1 shape, on all five.

Since 2026-12-15 the SSD1677 X4 Pro and X4 Classic compose too, in both ping-pong states: nine boards, and 17 print
`n/a`. Their builds never lend the second buffer, so every row in every variant keeps the displayed frame and goes
one-pass, with no hard violation; their 17 cases and 200 walks are clean with and without it.

**A3 rows and walks** (master's pin `0761be1d`). In rows `lend`, `bb`, `img` and `bbt` the `A3` variant keeps the
displayed frame and `beginOnePassMask()` accepts on all five; `A7` loses it and goes two-pass, leaving 1,077 gray
pixels on the X4 and 1,074 on the X3. `A3`'s walks fail on no board; `A7`'s fail 11 to 14 of 200 on each of the eight
C3 boards, an overlay drawn over a write buffer the display does not know.

**With SQUID** (2027-01-01, the SDK commit that brought its model): `t5s3-squid` passes its 34 hand cases and 200 walks in
every variant, dual and single buffer, and 100 more walks in each with `--power-down`. The rows of all other boards are
those of master's simulator, line by line. Of the faults the SDK lists in `models/T5S3Squid.md` this harness finds the
ones an app call reaches: a refresh not waited for, a failed one not repaired, a panel taken for off while it is powered,
the edges of the other background.

**The `target` walks** fail through a lend that keeps the displayed frame (`lendScratch(DisplayedFrame)`) taken while
a deferred async FAST is pending, followed by pushes while lent: the first such push diffs against the wrong plane
(61,922 px on the X4 in the run with A3's operations; 2 walks of 200 with ping-pong off or unread, 6 on the X3
UC8279). Shrunk: `ReleaseSession > PageFastDeferred > LendScreen` and `StandingLend > PageFastDeferred > LendScreen`
(X4), `PageFastDeferred > LendScreen` (X3 UC8279). In `A2` and `A3a` the lends that push while out do not keep the
displayed frame, and their walks are clean; the target design's do, and the SDK has to settle this before A5. Replay:

```
python tools/display-sim/run_sim.py --sdk <tip> --flavour c3 -- --board pp-otp --app target \
    --replay ReleaseSession,PageFastDeferred,LendScreen
```

**Smoke programs.** Each exits with the hard violations of its acceptance runs; negative tests and runs that no app
path reaches print violations without failing the program. All exit 0 on all three trees except
`smoke_ssds3` on old and pin: when the PSRAM arena cannot be allocated, the facade's own lend, scribbled on and
returned before a gray pass, ghosts on every SSD1677 S3 board (X4 Pro, X4 Classic, Sticky: C2 46,623 px on the next
FAST; the three SSD1677 Picco panels the same in `smoke_picco`), and the same shape ghosts on the C3 UltraChip X4s in
`smoke_ucx4`. On tip all of these are clean; what remains is `displayWindow` with ping-pong off (C2, F12, no caller).

## Models and their evidence

Datasheets: [docs/vendor/](../../docs/vendor/) (`ssd1677.pdf`, `SSD2677.pdf`, `UC8179.pdf`, `UC8253.pdf`). There is no
UC8279 sheet. Full notes, with every command a model interprets, per file, beside the models in the SDK
([freeink-sdk/libs/display/FreeInkDisplay/test/host/sim/models](../../freeink-sdk/libs/display/FreeInkDisplay/test/host/sim/models)):

| Model | Boards | From the sheet | From the driver or a device record | Notes |
|---|---|---|---|---|
| `Ssd1677Model.h` | X4, X4 Pro, X4 Classic, Sticky | RAM window, `0x21`, `0x22`, LUT format and row = RED*2 + BW, the ping-pong bit | what the OTP modes do; the LUT's optical result | file header; `SsdS3.md` |
| `PiccoModel.h` | Picco, four panels | as SSD1677 and SSD2677 | OTP modes, stock tables, the `0x83` window | `Picco.md` |
| `Ssd2677Model.h` | Sticky (newer) | command set | OTP waveforms, table decode, row order | `SsdS3.md` |
| `X3Model.h` | X3, both drivers | PSR, CDI with N2OCP and DDX, DTM1/2, LUT registers | UC8279d layout (no sheet); LUT optical result | `X3.md` |
| `UltraChipX4Model.h` | X4, X4 Pro, X4 Classic with UC8179 or UC8279 | UC8179 as above, TSSET, partial window | OTP bank per forced temperature; all of the UC8279 | `UltraChipX4.md` |
| `MurphyA4Model.h` | Murphy, EEGO A4 | UC8253 sheet | plane role swap after a DRF (measured, in the driver); all of the UC8279C | `MurphyA4.md` |
| `SquidModel.h` | T5S3 | none (the MCU drives the panel) | squid's interface: the record it drives from, what each of its refreshes drives, what it does after a failure | `T5S3Squid.md` |
| `LgfxEpdModel.h` | T5S3 with LovyanGFX | none | a restatement of LovyanGFX Panel_EPD's diff logic and the driver's banks | `T5S3.md` |

A model never looks at what the host meant: it applies its rule to the controller's RAM.

The assumptions that a C1 or C2 verdict rests on, with the shortest device check for each, are in the handover's
"Verification so far". The rest (gray tones, cases outside the walks) are in the notes. The headline ones: the
SSD1677's OTP mode 2 drives only pixels whose RED and BW bits differ (A-SSD-1); ping-pong swaps BW and RED after every
mode-2 activation, and a power-down on its own undoes it (A-SSD-2, read back on an X4 on 2026-12-11 and 2026-12-15);
the X3's N2OCP copies new to old after every refresh (A-X3-3); an UltraChip X4 at the forced 90 C bank is differential
(A-UCX4-1).

## Findings beyond the refactor

Found by the simulator on 2026-12-09, outside L1 to L4:

- **Single-buffer build, SSD1677 without ping-pong:** a shadowed async push leaves RED one frame behind
  (`PageFastAsync > PageFastAsync > PageFast`, replay with `--single`). No env of ours builds this mode. Closed by S5
  (clean on `d4fac965`).
- **Murphy `displayWindow`** leaves the facade's previous frame stale (C2 1,153 px and C1 604 px on the next FAST;
  `MurphyA4.md`). Latent: `GfxRenderer::displayWindow` has no caller.
- **Text AA on the panel** (`_textAa` on the S3 SSD1677 boards) cannot be reached from the app, which passes Absolute
  only (`SsdS3.md`).
- **A stale `bw` in `cleanupGrayscaleBuffers`** is trusted by the UC8279 X4 driver on the PSRAM boards too
  (`UltraChipX4.md`); reached only if the arena cannot be allocated.
- **T5S3 at 33 to 38 C:** the clean bank lands the light AA level on the white rail, C1 2 px until the next push
  (`T5S3.md`, `SIM_T5S3_TEMP_C=35`). Unrelated to lends.

## Limits

- Black, white and "on a tone". No gray levels, ghosting from waveform quality, DC balance, temperature (but the
  LovyanGFX T5S3's bank), VCOM, busy timing or deep sleep. Of power only what the Chip check asks of SQUID.
- OTP waveform contents are in no sheet; what they do is taken from the drivers' records.
- Every refresh completes before the next call, but with SQUID, whose task the calls overtake. Nothing is drawn or lent during a waveform except through the three
  calls meant for it (`triggerDisplayAsync`, `borrowSecondaryBufferDuringRefresh`, the gray frame).
- Not in the operations: the reader's pre-rendered page held in the write buffer across another lend (lanes B and C),
  the reader's forced HALFs after a popup, window refreshes, 16-level images, sleep and wake, the PSRAM arena failing
  (smoke runs only).
- Walks mix operations the app does not chain (a gray pass after Book Search's lend). A shrunk sequence is a statement
  about the facade and driver; match it to an app path before calling it a field bug. The hand cases are app paths.
- The operations restate the app's call sites by hand. When a site changes, its operation has to follow; nothing
  checks that.
- The UC8279 family (X3 run d, X4, the A4's UC8279C) is modelled from the drivers' tables alone.
