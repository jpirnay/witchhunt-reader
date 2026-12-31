# BLE keyboards and page turners

Status: **S3: steps 1-5 merged (#953, #955, #956, #957, and all S3 release envs in #1036). C3: decided
2026-11-29, the X3 first, with the pooled session (E1-E3 below). Learned keys per remote (step 6) merged (#961). The C3
(step 7) merged: its core build (#960), the standing lend (#962), the radio on the C3 (#963), its restart once the
page is up (#964), the radio off for Wi-Fi (#965), the X4 run (7.6, passed), and the release envs (7.7, #1036)
([ble-c3-handover.md](ble-c3-handover.md) has the C3 handover notes).** A Bluetooth LE page turner serves reading; typing into the existing text fields is marginal, and a text editor is
out of scope (`SCOPE.md`).

The measurements behind this page are on three branches that are never merged:

- `chore/ble-c3-spike`: the C3 build-time measurement of both Espressif controllers on the prebuilt core
  (`docs/ble-keyboards-handover-2026-11-27.md` there) and the `CMD:BLE` probe (`src/BleSpike.cpp`).
- `spike/ble-c3-rebuild-gate`: the probe on the rebuilt C3 core with the flash-only controller
  (`docs/ble-gate-on-rebuild-2026-11-28.md` there).
- `spike/ble-s3-probe`: the probe on the S3 boards, on top of the TinyUSB device-only build.

The C3 figures assume the core rebuild with the #4212 trim (`docs/design/c3-core-rebuild.md`, merged in #950), the S3
figures the TinyUSB device-only build (`docs/tinyusb-build.md`, #951): each gives back about what BLE costs while it is
off.

## The S3 boards: the SDK host on NimBLE, host in PSRAM

**Decided by the measurements.** The SDK's `BleKeyboardHost` (`freeink-sdk/libs/network/BleKeyboardHost`) on
NimBLE-Arduino 2.5.1, the prebuilt core's controller, NimBLE's host in PSRAM through CrossPoint's forced include
(`s3_nimble_psram.h`, #3785). Internal RAM free / largest internal block from `CMD:STATE` at Home:

| | X4 Pro | T5S3 | Picco |
|---|---|---|---|
| master | 186,192 / 139,252 | 132,512 / 90,100 | 182,052 / 139,252 |
| TinyUSB device-only | 211,672 / 163,828 | 157,728 / 114,676 | 207,532 / 163,828 |
| + BLE linked, radio off | 180,920 / 139,252 | 126,968 / 81,908 | 176,780 / 131,060 |
| + NimBLE host up (`HOST`) | 134,312 / 94,196 | 80,320 / 38,900 | 130,212 / 90,100 |
| after `HOST_OFF` | 180,628 / 102,388 | 126,620 / 51,188 | 176,524 / 131,060 |

- Linking costs about 30.8 KB of internal RAM at every boot (the controller's IRAM and static data); the TinyUSB build
  pays all but 5.3-5.5 KB of it. The host up costs 46.6 KB more on all three (upstream measured 46,508 B on its X4
  Pro), and gives all but 300 B back when it stops; the largest internal block does not always come back.
- Flash: +219 KB (x4pro 5,963,849 → 6,183,093 B; 370 KB left in the slot).
- The controller alone (raw HCI, `CTRL`) costs 35.8 KB on the X4 Pro; it runs, scans and stops cleanly on all three.
- USB Drive works with BLE linked (X4 Pro). Wi-Fi and TLS beside a linked remote: step 4 of the plan.

### A real remote: the Free2

Measured with the X4 Pro probe (`spike/ble-s3-probe`, `CMD:BLE:SCAN/CONNECT/RECONNECT/KEYS`) and the owner's Free2:

- **The firmware decides the radio.** As shipped (phone/tablet firmware) the Free2 is Bluetooth Classic only (keyboard
  class 0x002540, A2DP/AVRCP/Handsfree profiles) and the S3 hears nothing over LE. Reflashed over USB to the Kobo/PC
  firmware (Hanlinyue's updater) it advertises as `Free2-M` over LE with the HID service. The C3 and S3 have no Classic
  radio, so the user guide has to say so.
- Bonding (Just Works) 3.9-4.0 s, reconnect after a host restart 3.7 s. Keys arrive as an 8-byte keyboard report on
  report 1: Left Arrow (0x50) and Right Arrow (0x4F) in its left/right mode, release 60-90 ms after the press.
- **The SDK dropped the link on idle; fixed in step 2 (#955) and upstream (Free-Ink #236, merged 2026-12-01).** The
  Free2 asks for an interval of 20-30 ms, peripheral latency 10 and a 6 s supervision timeout; `BleKeyboardHost`
  rejected every peripheral request (`onConnParamsUpdateRequest`) and kept its own 12-24 / 0 / 8 s. The remote napped
  anyway, and the link died by supervision timeout (HCI 0x08) about 8 s into every idle; presses during the 3.7 s
  reconnect were lost. With the request accepted the link held 22 minutes and presses after 2.5 minutes idle arrived
  about 1 s later. The fix: accept the interval and latency, keep the
  supervision timeout at 8 s or more (the SDK chose 8 s for long blocking renders, ea75c718). This is likely CrossPoint
  issue #4313 ("never reconnected inside a book").

### Remotes CrossPoint knows

From CrossPoint's issues, PRs and code (`upstream/develop`, 2026-11-28). What each gets here:

| Remote | Keys | CrossPoint | Here |
|---|---|---|---|
| HanLinYue Free3 / Free3-R (`Free3`) | page buttons raw `02 00 00` / `01 00 00` (Consumer 0xE9/0xEA in its R mode); third button tap `00 02 00`, hold `08 00 00` | works; third button by the SDK profile (chapters), page buttons learned (#3785, #3197) | third button: a held Page Forward / Page Back; page buttons by their decoded key |
| BOOX Keypage | report 3: 02/04 forward, 01/08 back | built-in table (#3785) | the SDK profile |
| Free2, Kobo/PC firmware (`Free2-M`) | Left/Right Arrow (reversed) | the e-paper firmware (`Free 2`) never reconnected in a book; Kobo/PC firmware fixed it (#4313) | the arrows, turned round by Swap Remote Keys (step 3, global); per remote with the learned keys (step 6) |
| Kobo Remote / tolino flip | Down Arrow (big button), Up Arrow | the default keys (disc. #4088) | the arrows |
| Flic Duo, HID keyboard mode | arrows in a bare key array | SDK fix 9ab48735 (Free-Ink #148) | in our SDK pin |
| A video-app remote with four arrow keys (touch screen on report 2, consumer keys on report 1) | arrows: a swipe of ten frames; camera: a tap in the middle; one key sends points that never touch | not known | each swipe or tap is one press (SDK `TouchGesture.h`); swipes turn as the arrows, a tap once taught; the points that never touch do nothing |
| IINE Gamebrick, a video ring | not recorded | work (#2418, disc. #117) | not known |

CrossPoint's default keys (`pageActionFor`): Left, Page Up, Up, Backspace, Volume Down, Scan Previous back; Right, Page
Down, Down, Space, Enter, Volume Up, Scan Next forward. Ours are the same, the volume pair included (the owner's choice,
2026-11-28: a remote turns the same way in both firmwares). Nothing in CrossPoint names a camera shutter, an 8BitDo, a Kindle remote or a foot pedal. Open there: #4280 (BLE
off until the chapter is built), #4416 (remote turns in the reading statistics; ours take the button path, PR 2), #4389 (Lock
Controls), #4304 (a passkey is never shown).

## The C3 boards (X4, X3)

**Decided 2026-11-29 (the owner): BLE on the C3 too, the X3 first, with the pooled session (option 2 as E1-E3 below
made it work).** Measured on an X3, flash-only controller (`CONFIG_BT_CTRL_RUN_IN_FLASH_ONLY=y` in the
rebuild, CrossPoint's `patch_arduino_ble_controller.py`), free / largest block:

| | Home | in a book (`alice-illustrated.epub`) |
|---|---|---|
| trim build, no BLE | 79,584 / 61,428 | 72,688 / 61,428 |
| BLE linked, radio off | 69,432 / 51,188 | 62,300 / 57,332 |
| controller alone up | 39,416 / 36,852 (30.4 KB) | 32,768 / 29,684 (29.9 KB) |
| controller alone up, cut down (2 activities, small scan caches, no advertising or test mode) | 42,536 / 38,900 (27.1 KB) | 35,692 / 32,756 (26.9 KB) |
| NimBLE host up | 18,424 / 15,860 (51.3 KB) | 11,396 / 8,692 |

- The flash-only controller runs on the X3 through the rebuild: `run_in_flash=1`, every HCI command answered,
  advertising reports seen, up in 37 ms. Flash +380 KB on the trim build (+235 KB against master), 157 KB left.
- **NimBLE does not fit** beside the two-framebuffer reader: 11 KB free and an 8.7 KB largest block in a book.
- **The controller alone does not fit either, on the soak.** Controller up at Home, then
  `Through the Brazilian Wilderness.epub` opened uncached and 100 page turns, a dictionary lookup and three chapter
  jumps: no panic, the secondary buffer stayed, but 8 chapter builds stopped at under 9 KB free ("Low heap … aborting
  parse before paragraph layout") and kept partial sections of 3 pages, the lowest free since boot was 7,252 B and the
  largest block at the end 21,492 B. The bar was a lowest free of 12 KB and a largest block of 28 KB. The cut-down
  controller saves 3 KB; the analysis put the room needed at about 8 KB (a controller under 22 KB).
- One start and stop in a book can halve the largest block for the rest of the boot (30,708 B after one cycle).
- With the radio left on, a hand-written keypress-only host (scan, connect, Just Works pairing on the controller's AES,
  minimal GATT for HID notifications) would add little, but its floor is the controller's.

The options:

1. **No BLE on the C3.** The S3 boards carry it.
2. **The reader goes single-buffer while the radio is up** (+52,272 B on the X3, +48,000 B on the X4): no
   anti-aliasing and no build arena while a remote is in use, and a chapter build then needs the radio stopped.
   **Chosen**, in the form E2 and E3 measured: the radio's memory in a pool inside the lent secondary.
3. **A hand-written host, with the radio up only between chapter builds**: stopped for every build, restarted after the
   page shows, at most once per boot into room kept for it. Every start costs the 37 ms plus the reconnect of the remote,
   and fragmentation after a stop is what upstream's X3 work fought for months (#2527, #3785, #4074, #4280).

### The single-buffer session, measured (scheme 2)

On the X3 (trimmed core, the controller cut down, NimBLE, the Free2 linked; `spike/ble-c3-rebuild-gate`,
`docs/ble-gate-on-rebuild-2026-11-28.md` there):

| In `alice-illustrated.epub` | free | largest |
|---|---|---|
| reader, two framebuffers, radio off | 59,692 | 55,284 |
| secondary released | 112,864 | 55,284 |
| + NimBLE host up and the Free2 linked | 58,304 | 55,284 |

At rest it fits: the radio's memory lands in the released buffer's hole. The soak (the uncached 16 MB book, the
secondary kept released, 30 turns and three chapter jumps) **fails**: the reader takes the secondary back on a book open
and retries the realloc on every render while it is gone (345 failed attempts); builds lose the secondary as their
scratch (19 parses aborted, 6 pictures dropped for want of the 32 KB inflate ring, chapters with no pages, lowest free
4,972 B); the link dropped 13 times during builds (the remote's 6 s timeout); and after the radio stopped the heap had
113 KB free in pieces (largest 40,948 B), so the secondary came back only after a reboot. To work, the scheme needs
builds and picture decodes inside the write buffer while the old page stays on the glass, a reader that knows the
session, the radio's memory in a pool of its own so the heap keeps its shape, and a supervision timeout above the
longest build stall.

### What makes it work: the clock, a pool, yielding to builds (E1-E3)

Same X3, branch and remote (`docs/ble-gate-on-rebuild-2026-11-28.md` there):

- **E1, the CPU clock.** The C3 drops to 10 MHz in every waveform wait and after 500 ms idle (`HalPowerManager`). With
  the clock held while the host runs, as CrossPoint does and #953 does on the S3: 40 refreshes, no drop, 13 of 13
  presses. Without: the link dropped 31 s later and reconnects failed at service discovery, 0 of 10 presses. The soak's
  link drops were the clock; its heap failures were not. `BleHid.begin()` with 44 KB free / 30 KB largest hung the
  loop task: a C3 start needs a heap check first.
- **E2, a pool in the lent secondary.** The secondary framebuffer (52,272 B, never in the heap) registered as a private
  heap; the controller's allocator (`btdm_osi_funcs_register`, patched in the table copy `bt.c` passes) and NimBLE's
  (`--wrap` of `nimble_platform_mem_*`) served from it. Five sessions with the Free2 linked, 30 turns each: pool peak
  34,272 B, nothing routed to the heap, about 20 KB of radio memory outside it (stacks, objects, queues), the heap at
  ~39.7 / 36.9 KB during a session, the pool empty after every stop, the buffer back and the largest block unchanged
  (51,188 B). A restart relinks in 3.7-3.8 s.
- **E3, the session yields to builds.** Before a chapter build, Background-C's borrow and a release or realloc of the
  secondary, the radio stops, the empty pool is checked and the buffer goes home; 3 s after, the loop task borrows it
  again and restarts the radio. Background-B's look-ahead is refused during a session. The M2 soak again: 0 aborted
  parses (19 before), 0 dropped pictures (6), 0 failed reallocs (345), lowest free 27,432 B (4,972), full chapters, the
  buffer back at the end. Reading in a session: 37-41 KB free, 32-37 KB largest. The cost: the remote is deaf for
  about 8 s at the start of an unbuilt chapter (build, 3 s settle, 3.8 s reconnect); look-ahead built before the
  session makes most crossings plain loads.

Follow-ups from that E1-E3 spike: the shorter settle (resume once the page is on the glass) later landed in step 7.4
(#964), and the X4 (a 48,000 B secondary, which its fast refresh needs) was validated in step 7.6 below; faster reconnect
remains open.

## The controller's memory at boot: dropped

`bleInUse()` from a setting (memory released at boot when BLE is off, a reboot to switch it on) gives back 1,176 to
1,264 B on the X3 and leaves the largest block unchanged (`KEEP=0` against `KEEP=1`). Not worth a reboot.

## Plan (S3 first)

One concern per PR; each on X4 Pro, T5S3 and Picco (Murphy, X4 Classic, EEGO A4 build only).

1. **Radio owner** (merged, #953; `src/BleRadio`, dev envs only): starts and stops `BleHid`, polls it from the loop task, stops it for USB Drive,
   sleep and an idle time without a link, declines light sleep while up (`HalPowerManager`); a `HalCapabilities`
   predicate; no FreeRTOS task of an activity's. Host tests for its rules (CrossPoint's `RadioPolicy.h` is a model,
   with our numbers).
2. **Input** (merged, #955): `src/BleRemoteKeys.h` turns the SDK's raw button edges into Page Forward / Page Back presses
   (CrossPoint's keys: arrows, Page Up/Down, Space, Enter, Backspace, the consumer volume and track keys; the SDK's Free3
   and BOOX Keypage profiles by raw code, the Free3's chapter key as a hold), a
   hold from the remote's own press and release times at the hardware buttons' 1 s; `BleRadio` injects each through
   `MappedInputManager::injectRawPress()` with the physical index the user's mapping gives the button, so remapping,
   press types, button actions, the reading statistics and the sleep timer all apply (CrossPoint's separate path is
   #4416's bug). With it the SDK's connection-parameter fix above (`acceptPeerConnParams`; upstream as
   Free-Ink #236). Swapping the two directions (the Free2's right key sends Left Arrow) is step 3's,
   for all remotes; for one remote it comes with the learned keys, step 6.
3. **Settings row and pairing screen** (merged, #956): Settings > Controls > Bluetooth Remote
   (`src/activities/settings/BleRemoteActivity`): on/off (`bleRemote`), a search that lists HID remotes first, pair,
   forget, Swap Remote Keys (`bleSwapKeys`, global). The radio follows the setting (`BleRadioPolicy::decide`): up while
   it is on and a remote is saved or the screen is open, paused while Wi-Fi is up, asleep after the idle time until a
   book opens, a key is pressed in one, or the screen opens. A Toggle Bluetooth Remote button/gesture action
   (`BTN_TOGGLE_BLE_REMOTE`, offered only where `HalCapabilities::hasBleRadio()`, `ButtonActionOptions.h`); switching on
   with no remote saved opens the screen on its search. Learned bindings per remote are step 6. On the X3 its rows
   cost the Settings screen 1.6 KB of heap (8 B a row), given back in #958.
4. **Wi-Fi beside a remote** (merged, #957): the reader's background KOReader sync runs beside the radio where the heap
   has room (`KOReaderAutoSync::heapAllowsBackgroundSession`, the Wi-Fi session's 67.6 KB floor). X4 Pro, 2026-11-28,
   the Free2 linked: 59 presses turned 59 pages through two syncs; association took 31.4 KB of internal RAM beside the
   radio (52.6 KB free, 31.7 KB largest at the low point); the TLS handshake 620-669 ms against 464 ms with the radio
   off; 1 of 3 PUTs got no answer and its retry did. Where there is no room (T5S3: 66.6 KB free with the radio up, so
   every background sync was skipped while a remote was on) the radio steps aside for the session
   (`BleRadio::yieldForWifi`, stopped in 53 ms) and starts again after it (11 ms, the Free2 relinked). Wi-Fi screens
   (File Transfer, OPDS, updates, ...) stop the radio: an upload ran 25-45 % slower beside it (2 MB over WebDAV,
   143-150 against 184-274 KB/s), and nobody turns pages there. Not measured: the Picco (more internal RAM than the
   X4 Pro), a wake pull and a sleep push.
5. **Release envs** on (merged, #1036, with the C3's in step 7.7): every S3 release env links `[ble_s3]`, the experimental
   boards' included. The owner's decision of 2026-11-30, after the runs above; the Free2 is the only real remote that
   ran. The Free3, a BOOX Keypage and a volume-key shutter are known only from CrossPoint (the table above).
6. **Learned keys per remote** (merged, #961): Settings > Controls > Bluetooth Remote > Remote Keys teaches a remote's key
   to stand in for Next Page, Previous Page, either of them held, Confirm or Back, so a remote whose keys none of the
   built-in tables know still turns pages, and the Free2's reversed arrows are fixed for that remote alone. The key
   presses the device button, so remapping and the button actions apply to it (CrossPoint's Map Buttons, #3785, maps to
   reader actions instead). A taught key comes before the SDK's profile and the decoded key, and takes its button from
   the built-in keys; Swap Remote Keys turns only the built-in keys. One 42-byte record per remote in
   `/.crosspoint/ble-remotes.bin` (eight at most), read when the remote links: only the linked remote's table is in RAM.
   X4 Pro with the Free2: the two keys swapped by teaching (4 and 10 presses, one turn each; the key whose button was
   taken did nothing), back from the card after a reboot, the record gone with Forget. C3: +248 B flash (strings).
7. **The C3 (X3 first)** (merged): the pooled session above, in the `default` dev env first and then the release envs, in these PRs:
   1. The flash-only controller in the rebuilt C3 core, no BLE code linked (merged, #960).
   2. A standing lend of the secondary (merged, #962): the block lent until something needs it, and given back through
      the holder's callback. Builds, first-open indexing, the Wi-Fi trim and sleep ask for it first; a borrower's
      return never ends it. Measured on the X3 with a test holder (`CMD:LEND`).
   3. The radio on the C3 (`[ble_c3]`, merged, #963): its heap in a pool in the standing lend (the OSI patch and NimBLE
      wrap of E2, checked when building and at boot), the clock held while the host is up (E1), and a C3 profile in
      `BleRadioPolicy` (the S3 start gate would refuse on the X3). Up in a book and on the Bluetooth Remote screen
      only, once the block has been home 3 s. X3 with the Free2, 2026-11-29: on in 17-49 ms, pool 34,216 B (peak
      34,316), no spills; the reader's heap 62.4 -> 45.9 KB, largest block 41-43 KB; paired in 3.7 s. A chapter built
      on a turn: reclaim 27 ms, build 3.7 s, radio on 7.3 s and linked by 10.5 s after the press, two presses lost in
      between; a reopened book reclaims too (87-186 ms), relinked 8-14 s after the open; sleep reclaims (177-186 ms).
      Text AA is skipped while the block is lent (turns 1.09 s, against 1.23 s with AA). The lend first drops the
      reader's pre-rendered page (its capture hook, now `redrawVisibleFrame()`), or the next turn showed the page on
      screen. Flash +401 KB (98 % of the slot, six map pages; link-time optimisation has since given four pages back,
      `docs/design/lto.md`), static RAM +9.1 KB. (The X4 was still untested at #963; it was
      validated in step 7.6 below.)
   4. The radio back after a build, once the page is on the glass (merged, #964): the block is taken again as soon as it
      is home and the screen has settled (`ActivityManager::busyReason(false)`: no frame queued or painting, and the
      reader's page complete as `CMD:IDLE:SCREEN` counts it, its frame and its gray), not 3 s after it came home. The
      3 s stays as the fallback for a screen that never settles. A book's open starts that wait again, so the radio no
      longer starts on a block that has been home since Home only to stop for the first section's build.
      The look-ahead the old settle let in gets nothing while the lend stands anyway. X3 with the Free2,
      2026-11-30, a Page Back press into an unbuilt chapter (two runs): reclaim at +0.4 s (24 ms), the chapter built
      by +4.0-4.1 s, the radio on at +5.1-5.2 s (7.3 s before), the link by +8.6-9.0 s (10.5 s before); the presses in
      between were lost, every one after the link arrived. The 1.1 s from the block's return to the start is the
      page's redraw and its gray. A reopened book with an unbuilt chapter: radio on 6.1 s after the open, linked
      13.4 s after (the Free2 took 7.4 s that time, 4 s in the other runs). A book opened from Home on a built chapter:
      the radio waited for the page and its gray, 1.7 s after the reader's onEnter. Six starts, no fallback, no
      refusal, pool peak 34,272 B, no spills. Flash +150 B (CI), static RAM unchanged.
   5. The radio stopped for every Wi-Fi session on the C3 (merged, #965): `BleRadioPolicy::runsBesideWifi`, false on the
      C3, so a radio that is up stops as soon as Wi-Fi is on, screen or not, and nothing starts it until Wi-Fi is off
      (the owner, 2026-11-30: no remote is needed during Wi-Fi). The S3s keep the remote beside their background sync.
      The C3 has no background session (`CROSSPOINT_KOREADER_AUTOSYNC` needs PSRAM, so the sync's heap gate and
      `yieldForWifi` never run there), and every Wi-Fi session it has trims first (`trimMemoryForNetworkSession()`
      reclaims the block, which stops the radio) and restarts after; the rule makes that the radio's own. X3, a KOReader
      sync started from a book with the Free2 linked: the radio stopped in 4 ms at the sync screen's trim, 2.4 s before
      Wi-Fi started, and stayed off through the session; after it the X3 restarted into the page and the radio was on
      4.7 s after boot. The Free2, cut off about 70 s, had gone to sleep and did not relink by itself: the next key
      press woke it and still arrived, about 3.4 s later.
   6. The X4: the SSD1677's RED seed and single-buffer FAST while the block is lent. The owner's X4 run, 2026-11-30
      (#964's build, the Free2): passed. RED is seeded before every lend; turns while the block is lent are FAST from the
      pre-rendered page, about 0.58 s from the press, and the owner saw no ghosting on turns, the reader bars, a new
      chapter's popup and first page, the sleep screen or the page after waking. The pool is 34,216 B of the 48,000 B
      block (peak 34,316 B), no spills; a start takes 17-53 ms. The reader with the radio up after a fresh boot: 58,692
      B free, 53,236 B largest (the start 79,428/65,524 -> 61,324/57,332); in a boot where the radio had run on the
      pairing screen first, the largest block stayed at 32,756 B. A press into an unbuilt 214-page chapter: its first
      page up at +0.64 s, the radio on at +9.8 s, linked by +13.9 s.
   7. The release envs (merged, #1036): `gh_release` and `gh_release_rc` link `[ble_c3]`, as `default` does; `slim`, a
      measurement build, stays without. The owner's decision of 2026-11-30, after steps 7.3-7.6. Each release env now
      differs from its dev env only in the build's own flags (no serial test API, info-level logging, the version).

Open from the X4 run: the remote is deaf from a chapter crossing until the whole chapter is built and the radio has
relinked (13.9 s for 214 pages), while the chapter's first page is up and readable after 0.64 s, and nothing on the
screen says so (the owner). The owner, 2026-11-30: a sign that the chapter is still being indexed is likely more
helpful than one that the remote is paused. The reader keeps the build's page on screen at the build's end without
drawing it again (a refresh saved, the owner's call of 2026-11-15), so such a sign needs a rule for when it goes. The
other way out, the radio left up while the chapter builds, means a build without the secondary block (the soak of the
single-buffer session above shows what that cost).

Open, both small, planned for 2.61. They were left by the reviews of SDK #73 and #74; no remote that does it is at hand:
- **Three keys held at once:** the middle one counts twice. No effect is known on a page turner or in the reader.
- **The first long hold of a link:** on a remote that keeps a byte set in the frame it sends at a release, a button held
  for longer than 150 ms gives one extra key press. SDK #74 mended it from the first short click on.
- Where: `BleKeyboardHost` in the SDK. Next step: a host test for each, then the fix there.

Credit for what is ported: Tuan Q. Nguyen (@martinqnguyen) and Justin Mitchell (@itsthisjustin), CrossPoint #3785 and
#4074.

Not tested: the IDF warns that the flash-only controller may misbehave during a flash erase. No one has tested a
linked remote on the C3 during a flash-area write (the font cache, the language slot) or an OTA.

Not measured, from step 4: the Picco, a wake pull and a sleep push beside a linked remote. Reconnect time is open as
well: the Free2's own relink takes 4-7.4 s (step 7.4).
