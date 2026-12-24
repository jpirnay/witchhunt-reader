# Boards and touch

Status: open items as of 2026-11-23. The early items come from the 2026-08 multi-board bring-up and touch-migration
notes (removed, in git history); the later ones from device checks and the upstream triage.

Background for all of these is in [Board Support](../contributing/board-support.md) and
[Touch Architecture](../contributing/touch-architecture.md). Display items from the same sources
(the LGFX write-buffer copy before `displayGrayBuffer()`, the pre-render waiting for the deferred
AA pass, the PanelSel/baseline-model split) are in [Display and refresh](display-and-refresh.md).

## Light sleep with the frontlight

Open: the T5S3 never takes idle light sleep, and the Murphy M3 takes none while its light is lit.
`HalPowerManager::lightSleep()` declines on a board with a PWM frontlight while the light is lit and would go dark
(`rejFrontlight`), or while its touch cannot wake the chip. The X4 Pro sleeps with the light on or off: how, and what
was measured, is in [board support](../contributing/board-support.md), "Gotchas".

Why it matters: idle light sleep is the main idle-power saving. On Home with no sleep timeout and the
light off, a Murphy that could not light-sleep lost about 40 % of its charge in 10 h (user report, #812).

Next: (1) the T5S3 has the X4 Pro's touch controller, so `FREEINK_GT911_INT_WAKE` is the candidate; check first that
its INT pin can wake the chip and that its unit holds the line low until a report is read. (2) A lit light on the T5S3
and the Murphy: `FREEINK_FRONTLIGHT_LS` clocks the PWM from RC_FAST, or from the crystal where RC_FAST is too slow for
the PWM (the Murphy's 25 kHz at 10 bits, as on the X4 Pro). Film the light asleep and awake before setting it. (3)
Drain per hour on battery was measured on neither the Murphy nor the X4 Pro, only the share of light sleep.

Where: `lib/hal/LightSleepGate.h`, `HalPowerManager::lightSleep()`, `HalGPIO::armTouchWake()`, the SDK's
`FrontlightManager`. `CMD:LSLEEP` (`docs/serial-test-api.md`) runs it on a board that hangs on USB.

## Card reads in light sleep on the SDMMC boards

Open, untested: #1224 holds the SPI bus across each light-sleep slice, so a slice no longer stops the chip in the middle
of an SD or panel transfer. In #1203 such a stop on an X4 broke a page read, and the reader's recovery switched Auto Turn
off. Storage on the boards that mount their card over SDMMC (the X4 Pro, the Murphy M3, the BOOX Picco and the X4
Classic) does not take that bus (`sdSharesDisplaySpiBus()` in `lib/hal/HalStorage.cpp`, the note in `HalSpiBus.h`). On
those four a slice can still stop the chip during a card read that another task started. Their panel transfers are
covered, because every `HalDisplay` entry point takes the bus on every board.

What is known: the C3's failure came from its pads. Its prebuilt sdkconfig sets `CONFIG_ESP_SLEEP_GPIO_RESET_WORKAROUND`,
so card select and clock float while the chip sleeps. The S3's prebuilt sdkconfig leaves that option unset, so the pads
keep their setting (the S3 envs link the prebuilt core; the core rebuild in `platformio.ini`, `[firmware_tuned]`, is C3
only). Nobody has tested what an SDMMC transfer does when the chip stops in its middle for one slice (50 ms, or 250 ms
where every input wakes the chip) and then resumes, and no user has reported a failure.

Why it matters: the #1203 failure needs only a render pass that starts its page read during a slice. The #1203 test
build on an X4 counted 216 such passes in 20 minutes of Auto Turn on battery. On 2.58, without the bus held, one of them
broke the page read after three turns.

Next: a device run first. Use an SDMMC board whose gates let it light-sleep (the Murphy declines while its light is lit,
see "Light sleep with the frontlight" above). Run it on battery, because `lightSleep()` declines while USB is connected
(`rejUsb`); the counts have to go to the card. Run Auto Turn at 10 s for 20 minutes or more, and count two things: the
render passes that took their Lock during a slice (`currentLockMode != None` right after the slice in
`HalPowerManager::lightSleep()`), and the page reads that failed (`[PGE] Deserialization failed`, `Page N load failed
... evicting caches and reloading section`). If reads fail, the candidate fix is to try-take `storageMutex` beside the
SPI bus in `lightSleep()` on the SDMMC boards. Every `HalFile` read and seek holds it (`HalStorage::StorageLock`), it
exists on every board, and a try never waits, so the lock order (SPI outer, storage inner) is not at risk. It needs an
accessor, because `storageMutex` and `StorageLock` are private to `HalStorage`.

Where: `HalPowerManager::lightSleep()` (`lib/hal/HalPowerManager.cpp`), `HalStorage::StorageLock` and
`sdSharesDisplaySpiBus()` (`lib/hal/HalStorage.cpp`), `lib/hal/HalSpiBus.h`.

## SD clock on the T5S3

Open: `HalStorage::begin()` holds SD-over-SPI at 20 MHz on S3 boards whose card is on SPI and whose profile leaves
`sd.spiHz` at 0, instead of the SDK's 40 MHz default. Of the supported boards that is only the T5S3; the EEGO A4's profile asks
for 20 MHz itself, and the X4 Pro, the Murphy M3, the BOOX Picco and the X4 Classic mount over SDMMC. The experimental Sticky, an S3 with its card on SPI, is clamped too.

Why it matters: if the clamp is not needed it halves SD throughput on the T5S3.

Tried: nothing; the clamp was a precaution. The SD card may have worked at bring-up because the board layer
deselects the LoRa radio on the same bus (the SDK's `prepareSdBus()`, BoardT5S3), not because of the lower clock.

Next: one T5S3 build at 40 MHz, then a book open, a section build and a USB-drive transfer. Keep
the clamp only if mounts or reads fail.

## BUTTON_TRACE scaffolding

Open: `-DBUTTON_TRACE=1` is commented out in `[lilygo_board]`, but `[env:murphy]` builds with it, so it is a live
diagnostic there. Its code is in `HalGPIO::sampleOnce()` (raw button, Home key and touch-release lines),
`GestureEventManager`, `TouchGestures.h` and `ActivityManager.cpp`, and its touch-edge state (`touchTraceWasHeld_`,
`touchTraceDownNx_` and friends) sits in `HalGPIO.h` under `FREEINK_CAP_TOUCH` only, not under `BUTTON_TRACE`. The
`[lilygo_board]` comment still says to drop it once the board's input is settled.

Why it matters: the Murphy build uses it as a diagnostic, while its one comment calls it a bring-up aid
to drop.

Next: decide. To keep it, reword the `platformio.ini` comment the way the `LGFX_EPD_PUSH_TRACE`
comment beside it is worded and check that a trace build compiles;
[Touch Architecture](../contributing/touch-architecture.md#debugging-touch) already describes the
output. To drop it, delete the trace blocks in those four files and the state in `HalGPIO.h` in
one commit.

## FREEINK_X4PRO_FAST_DU_SHORTCUT

Open: the SDK's opt-in fast-DU refresh for the X4 Pro (`Ssd1677Driver.cpp`) is not enabled in
`[x4pro_board]`.

Why it matters: it saves about 85 ms per refresh. It is off because it skips the per-refresh
temperature load and power sequencing, and the C3 X4's equivalent (`FREEINK_X4_FAST_DU_SHORTCUT`,
also off in `[c3]`) produced ghosting and blotching over long sessions on some panels upstream.

Constraint: it applies only to SSD1677-batch X4 Pros. UC8179 and UC8279 batches use other drivers
and never reach it, and the X4 Pro on the bench is a UC8179 unit.

Next: an SSD1677-batch X4 Pro and a long reading session across temperatures, before enabling it.

## Device validation

Open: parts of the touch layer, the X4 Pro and the power code have no recorded device pass.

- The touch defaults in [Touch Gestures](../touch-gestures.md) have had one hardware session, on a
  T5S3 (2026-09-11). It found four faults, all fixed since. Whether the either-direction ten-page
  swipe is now reliable, and whether the gesture overview's labels fit legibly, were not checked
  again.
- The X4 Pro has run this firmware since the pre-flight fixes (PR #246), and display work has been tested on it since.
  There is still no recorded pass for its gesture set (the warm/cool right edge column, which only it and the Picco
  have), two-finger gestures on its GT911, or the input sampler's stack high-water with its GT911 (the 4096-byte stack
  was measured only on the T5S3).

Why it matters: host tests cover geometry, not what a thumb can reach or what a screen shows. The
first T5S3 session found four faults that 880 host tests and two board builds had passed.

Next: one session per touch board against the tables in [Touch Gestures](../touch-gestures.md)
and the on-device Gesture overview, built with `BUTTON_TRACE`; on the X4 Pro also read the
`btnSampler stack high-water` line.

Device checks still owed for the 2026-10-21 PRs (all X3-only):

- T5S3: cache clear (#538, touch answers and label fit in long languages), auto-pull open (#539),
  reader menu and page saves (#540), heap-restart latch (#541), header layout (#543, Lyra and the
  gesture overview's subtitle), and the OPDS temp-cover cleanup (#534, step 7).
- X3: the Home open that builds a chapter on the book-open HALF (#535), the Library path and Settings
  Keep/Reset of the cache clear (#538), the held-key steps of the password editor (#537).
- X4: Base's portrait side-box gap and the X4 keyboard in landscape (#543).

Device checks still owed for the faster cold opens (#789, #792): the T5S3, for the PSRAM build region (#789) and the
book indexed while its popup paints (#792). The X4, the Murphy M3 and the Picco have run them since (#802, #811,
#819).

The X4's clock asleep ([software-clock.md](../design/software-clock.md), "Not measured"): its error over a whole night
with Use Clock on, on battery, and the same on a second X4. The clock that the NTP sync finds is in the log
(`[CLK]`, with the rate before and after).

The Picco's touch in light sleep (inferred from the code, not seen on the device): the Picco light-sleeps in 50 ms
slices on battery, because the touch-wake test in `HalPowerManager::lightSleep()` applies only to boards with a PWM
frontlight, and nothing arms a wake for its TMA525C (`InputManager::touchPulseWakePin()` answers only for a CHSC6x).
If the TMA525C, like the GT911, keeps only its latest report, a tap shorter than a slice is lost. Next: short taps on
battery at Home; if some are lost, a TMA525C wake, or the X4 Pro's rule (decline while touch cannot wake).

Test API gap that blocks some of these: `CMD:HEAP:REFUSE` refuses decodes and reloads, but nothing refuses the
secondary-buffer realloc (it would make the fragmented-heap restart reachable). Held keys are there since #741
(`CMD:BTN:<key>:<ms>`, [Serial Test API](../serial-test-api.md)).

## Ten-page skip stops at a chapter boundary

Open: `EpubReaderActivity::jumpPages()` calls `stepPageStateLocked()` up to ten times. Crossing
into the next or previous spine item resets `section`, and the following step returns false
because there is no section, so "skip 10 pages" stops at the chapter boundary.

Why it matters: the outer-third swipe defaults (`gestSwipeInLeftZone`, `gestSwipeInRightZone`)
and the double-press button defaults (`btnDoubleLeft`, `btnDoubleRight`) all use these actions.

Ruled out: it is not why the ten-page swipe failed on the left side on the T5S3; that was
ergonomic, and the swipe now accepts either direction.

Next: carry the remaining count across the spine (for example, resolve a page offset once the new
section has loaded), or declare the stop intended and say so in
[Touch Gestures](../touch-gestures.md). Only the EPUB reader stops: the TXT, Markdown, XTC and line
readers' `BTN_PAGE_*_10` handlers move a whole-document page index by ten and clamp.

## No tappable scroll bar on lists

Open: no list has a tap target on its scroll indicator. Paging by tapping beside the thumb
(`ListScrollBar`, `ActivityManager::dispatchScrollBarTap()`) was removed when the lists moved to
FreeInkUI (cabc632e0, 2026-09-14). FreeInkUI's `list()` registers only rows as hit targets, and the
lists `BaseTheme` still draws show overflow arrows (`drawListOverflowArrows()`) with no target. Paging
by touch is a vertical swipe or a hint box; neither [Touch Gestures](../touch-gestures.md) nor the
user guide offers a scroll-bar tap.

Why it matters: the T5S3 has no Up key, and a scroll-bar tap was the most direct way back up a long
list.

Next: decide between (a) a scroll-track interaction in FreeInkUI's list, an SDK change that would cover every
FreeInkUI list, and (b) none, with [Touch Gestures](../touch-gestures.md) saying that a long list pages by swipe or
hint box.

## Long-press discoverability

Open: nothing on screen tells a touch user that a hint box can be held. A long tap on a hint box is
the only way to hold Back, Confirm, Left or Right on the touch boards
(`ActivityManager::dispatchHintStripTap()`), and some actions exist only as a hold, for example
long Back to go Home from a list screen (`UiListActivity`).

Partly done: `FileBrowserActivity` names most of its hold actions in the "short / long" form:
"» / Options" (`STR_LIST_PAGE_NEXT_OR_OPTIONS`) where Options is the hold of Right, "Right / Options"
in the cover grid, and in the Library "Up / Tab" / "Down / Tab" on the side hints
(`STR_DIR_UP_OR_TAB`, `STR_DIR_DOWN_OR_TAB`). The gesture overview marks taps and holds for the
reader zones. The browser still has two unnamed holds: long Back goes Home from a Books folder or an
opened author (the box says Back), and long Confirm on an EPUB opens it with a KOReader pull when
credentials are set (the box says Open).

Next: apply the browser's "short / long" form wherever a screen has a hold-only action.

## BOOX Picco: after the first build

Merged as #769. Board notes, including what the first unit showed on Onyx's table:
[Board Support](../contributing/board-support.md#onyx-boox-picco).

- **Validate on the device**: touch in the other three orientations (the SDK profile sets `swapXY` and `flipY`),
  Power / Up / Down and the double-Power Back, the light's warmth and that it is off in deep sleep, the battery
  reading; then the full install on our table (built, not run: `docs/design/lto.md`). Auto-rotate has been checked by
  hand in all four orientations. Recorded since: USB Drive (2026-11-28, `docs/tinyusb-build.md`), and a sleep by long
  Power with a normal wake (2026-11-27, `docs/network-stack-findings.md`, the Picco's Wi-Fi session-end run).
- **A boot-log error** on that unit, cause not looked at: `gpio_isr_handler_remove(): GPIO isr service is not
  installed`. A likely source, by reading the code only: `InputManager::begin()` in the SDK calls
  `detachInterrupt()` on the Picco's power pin at boot, and the IDF logs this error for a detach while no GPIO
  interrupt service is installed. Next: confirm with a boot log, then guard the detach.
- **Updates on the stock table.** Onyx's recovery installs `/update/firmware.bin` from the card. An action that erases
  otadata and restarts would hand the stock-table Picco to it, the way the stock app's Power + Volume Up does. Nothing
  is built. Next: decide whether a stock-table Picco should update from the card this way.
- **USB presence from the charger.** The charging bolt and "Charging" ask the charger, so a wall charger shows
  them (`HalPowerManager::isExternalPowerPresent()`, #795). `HalGPIO::isUsbConnected()` still sees the host link only:
  upstream asks the charger there too, which would also change light sleep, the serial-log gate and the USB wake on
  the Picco and the T5S3. Decide with the sleep item below.
- **Sleep on USB power.** Upstream keeps the Picco in light sleep while USB powers it, with a charge strip on the sleep
  screen, because deep sleep cannot see the charger; and it powers on when a cable is plugged in, since that pulses
  the wake line. Here the wake gate rejects that wake and the device sleeps on. Decide after seeing it.
- **GPIO5.** The SDK carries it as Confirm; what drives it on the device is not known.

## Motion sensor: power and the SDK gating

Status: tilt page turns and Auto-Rotate read the IMU through the SDK's `freeink::Imu` since #794 (2.53), on the X3
and the BOOX Picco.

- **Auto-Rotate keeps the gyroscope awake.** While it is on, the reader keeps the accelerometer and the gyroscope
  running: the SDK `Imu` has no accelerometer-only mode, and the orientation needs only the accelerometer. The current
  this draws is not measured. Next: measure it on the X3 with Auto-Rotate on and off; if it matters, add an
  accelerometer-only mode to the SDK.
- **The driver gating upstream.** `FREEINK_IMU_<PART>` (SDK pin ef99c6c) compiles only the IMU drivers a build's
  boards use; without it the C3 image grew by 10.6 KB. Offered to Free-Ink as #217, open.

## USB attach during light sleep on the X4 (CrossPoint #3082)

Open, unproven here: upstream reports an X4 that freezes when USB is plugged in while it idles in light sleep, and
reverted its light sleep; ours still sleeps in slices. `HalPowerManager::lightSleep()` declines while USB is already
connected (`rejUsb`), so the case is a cable plugged in during a slice. It arms only the timer, the power button and,
where there is one, the touch line (no `usbDetect` wake), and keeps the GPIO13 hold on while running, on purpose (the
GPIO13 comment there: the hold latches the pad's level through the sleep-time pull, and each slice releases it only
for the few instructions that drive the pad HIGH again and re-hold it).

Next: a device test first: plug USB into an idle X4 at a reader page, ten times. If it ever freezes, take only the PR's
second commit (arm `BoardConfig::ACTIVE.usbDetect` as a level wake, disarm after); its first commit, dropping the hold
after wake, goes against that. crosspoint-reader #3082 (open), Brian Pugh (@BrianPugh); its author had
no X4.

## Symbolized crash traces (CrossPoint #4477, closed)

Open: `/crash_report.txt` (written at the boot after a captured panic, `HalSystem::checkPanic()`) holds the stack as
raw hex words, which need the build's ELF to read. crosspoint-reader #4477 (David Boring, @david-boring) wrote
human-readable traces on the device from a compressed symbol table in the image; upstream closed it unmerged on
2026-11-15, preferring a host script that takes the crash report, fetches the matching ELF from CI and prints the
trace.

Constraint: an on-device table costs flash, and on the C3 each 64 KB of app growth costs the font cache one MMU page.
A host script needs each release's ELF kept; our release workflows do not publish them.

Next: decide. Upstream's way: keep the release ELFs and add a host script that decodes `/crash_report.txt` against
the matching one. The on-device way: measure the table for `default` first.

## Button cursor on touch boards (matcha-reader #719): decide

Lists always draw the selected row (`UiListActivity`), also on the touch boards (X4 Pro, T5S3, Murphy, Picco). matcha
hides the list and tab cursor until a button is pressed, and again on the next touch (one static flag in
`MappedInputManager`; its #791 keeps the list from jumping without a cursor). UX taste, no bug. Decide whether to take
it. matcha-reader #719, Eszter Schuffert (eszter007).
