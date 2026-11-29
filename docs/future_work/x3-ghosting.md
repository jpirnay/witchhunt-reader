# X3 ghosting on page turns, sleep and Home (reported 2026-11-29)

**Open. Cause not found.** Handover from the first investigation (2026-11-29), for whoever continues it on another
machine. It has the repo and the X3; it does not have the first machine's device backups, logs or session notes.
Line numbers are on master 3fc510e0e (SDK pin 2dcb3f95; the X3 driver is the same as at 3550cbf2).

## The report

The owner sees noticeable ghosting on the X3 that is new:

1. from one reader page to the next;
2. entering the sleep screen from the reader;
3. entering and leaving activities from Home.

It shows with the Sunlight Fading Fix on and with it off (the owner switched it off as a test on 11-29; it had been on
since 10-20).

## What the X3 ran

| When | app0 (the owner's firmware) |
|---|---|
| 11-20 to 11-27 | the plugin-events test build: `29b5a3f75` (head of PR #861) on master `c699a6187`, SDK `7ca8d884` |
| 11-27 to now | a `default` (dev) build of `9f95aeabb` (`chore/sdk-resync-2026-11-27`, merged as #946), SDK `3550cbf2`: 2.55 code, before #950, #960 and #962 |

- The report is about the 11-27 build. Test builds of other sessions ran only in app1, scripted, with app0 restored
  each time; the `feat/ble-c3-radio` build went into app1 after the report.
- app0's identity rests on its heap total (260,424 B; master after #950 is 263,5xx B). The version string is printed
  only at boot: read Settings > System Information to confirm it.
- Owner's display settings: `refreshFrequencyPages=20`, `textAntiAliasing=1`, `onePassTextAa=1`, Use Clock on, the
  Lyra Tiles Home.

## Ruled out

| Candidate | Why |
|---|---|
| The standing lend (#962), the Bluetooth pool (`feat/ble-c3-radio`), the C3 core rebuild and sdkconfig move (#950, #960), the `radioActive()` power gates | Not in the 11-27 build. Panel timings on the rebuilt core match the old one in the logs anyway (`X3_DRF_fast` 381-382 ms, `X3_PON` 127-128 ms, HALF ~2190 ms) |
| The settings refactor (#956, #958) reading a display setting wrongly | Not in the 11-27 build; `GET:*` read back byte-identical across those builds on this X3 |
| The Sunlight Fading Fix setting | Ghosting with it on and off |
| SDK `c514b028` + `d9bd3fac`, firmware `fcf165457` (11-25: early power-on at the key press, power-off not waited for) | Act only when the rails go down between frames, which is the fading fix's path. `beginPowerOn()` returns when the rails are up (`Uc8253X3Driver.cpp:121-122`); the unwaited POF is sent only on `turnOff` (`:104`, `:337`). With the fix off they touch only the first refresh after a 120 s idle power-off (`HalCapabilities.h:279`) |

## Still open

Changes that run with the fading fix on and off. Which group matters depends on when the ghosting started (next steps,
step 1).

**Between the 11-20 and the 11-27 build** (`c699a6187..9f95aeabb`, about 150 firmware commits; only the two SDK commits
above touch the X3 driver):

- Text drawing: the glyph blitter rewrite `571abd776`, `949626302`, `ff33903ee`, `67bf2ec24`. One-pass pages compose the
  frame and both gray planes from one glyph read. Host-tested against the old output (`test/glyph_blit`), not judged on
  glass. Matches symptom 1; the UI text goes through the same blitters.
- Home: the Lyra Tiles widget Home (darker, more cover area). On the X3, Home to an activity and back is FAST both ways
  by design (`clearsGhostsOnEveryScreen()` is false, `HalCapabilities.h:242`). Matches symptom 3.
- Settings: `93f422a99` stops minute-tick frames from counting toward Settings' cleaning HALF, so with Use Clock on
  that HALF comes less often. Matches symptom 3 for Settings only.
- Sleep: the sleep-picture changes (#869, `8d59af26a`, `7d586f660`, `afec37ffc`) and the X3's measured dither table
  (`3e2de6c63`). Matches symptom 2.

**Already in the 11-20 build** (SDK `a5ddee47`, `12c7230c`, 11-20): the X3 no longer re-uploads the previous frame
(DTM1) after a refresh, except after a full sync (`Uc8253X3Driver.cpp:364-375`). It relies on the controller having
kept the frame it drew. The idle power-off came in the same change. This affects FAST frames (menus, Home, image
pages), not one-pass text pages: those upload the old plane themselves (`Uc8253X3Driver.cpp:300`). It was checked on
camera on 11-20 for back-to-back B/W FAST only. It is the first suspect if the ghosting started before 11-27.

**Not software:** the unit or the room temperature (the X3's LUT banks have no temperature compensation). Plain FAST
ghosting below a chapter end was already seen on this unit on 11-05.

## Next steps

1. **Ask the owner** when the ghosting first showed: before or after 11-27, and whether the 11-20 build had it.
2. **A/B by build.** Put the 11-20 build into app1 and compare it with the owner's app0 (the 11-27 build) by eye, or
   with the lab camera if it is set up. Use the same book and the same walk each time:
   - six page turns (three on, three back);
   - reader → Home;
   - Home → Settings → Home;
   - a sleep from the reader (power key).

   Record each build's refresh types over USB with the steps file below.
3. **If the 11-20 build is clean:** make test builds of `9f95aeabb` with (a) the glyph blitter series reverted, then
   (b) `93f422a99` reverted. If neither cures it, bisect `c699a6187..9f95aeabb` (about 7 builds).
4. **If the 11-20 build ghosts too:** make a test build whose SDK uploads DTM1 after every refresh again (undo the
   `if (doFullSync)` guard at `Uc8253X3Driver.cpp:372`). If that doesn't cure it, compare with the 2.54 tag.

Change no panel code until a build comparison has pointed at it. Every suspect above was "checked" by reading or on
the host alone.

## Building and flashing the A/B builds

- **Build** each in its own worktree, from the repo root:
  - `git worktree add ../x3-ab-1120 29b5a3f75 && git -C ../x3-ab-1120 submodule update --init`;
  - the same for `9f95aeabb` into `../x3-ab-1127`;
  - in each, run `pio run -e default`.

  Both commits are before #950, so they use the stock C3 core. Their SDK pins are on `jpirnay/freeink-sdk` `witchhunt`.
  The `default` env has the serial test API (`docs/serial-test-api.md`).
- **The 11-20 binary:** the first machine also keeps the exact binary that ran
  (`~/.local/state/witchhunt-device-backups/2026-11-20-x3-events/app0-events-3.bin`). That build had two plugins and
  a month-wallpaper `/sleep.bmp` on the card. Check `/.crosspoint/plugins/` and `/sleep.bmp` before judging its sleep
  screen.
- **Flash only app1.** On the X3:
  - otadata is at `0xe000` (`0x2000` bytes) and app1 at `0x650000`; a slot is `0x640000` bytes;
  - the owner's firmware is app0: never write app0, the bootloader or the partition table;
  - never use `pio run -t upload`, which writes app0 and resets otadata.

  Before the first write, back up on the new machine:
  - otadata (`esptool --chip esp32c3 ... read-flash 0xe000 0x2000`);
  - the NVS partition;
  - the card's `/.crosspoint` files (`CMD:FS:GET`);
  - the settings (`GET:*`).

  Select app1 with an otadata record for it, and write the saved otadata back to return to app0. On the C3, run
  esptool with `--before default-reset --after hard-reset` in a single call; separate calls leave the chip in the ROM
  loader or asleep. The first machine's script for this, with both otadata records, is in
  `~/.local/state/witchhunt-device-backups/2026-11-29-x3-radio/` (`flash_x3.sh`, `otadata-now.bin`,
  `otadata-app1.bin`). Those three files hold no credentials. The `card/` and `nvs*.bin` backups beside them do (Wi-Fi,
  sync accounts): never put those in git.
- **Port:** use the X3's `/dev/serial/by-id/` node. Before any serial command, check that nothing else holds it
  (`fuser`). Another session (Bluetooth remotes, `feat/ble-c3-radio`) also tests on this X3; on 11-29 two sessions on
  one port garbled a test run.

## Refresh capture walk

Save the block below as `x3-refresh-walk.steps` and run
`tools/devctl.py --port <X3 by-id node> --log x3-capture.log --script x3-refresh-walk.steps` on any `default` build.
It is read-only and ends at Home with the book on the page it was on. The sleep is left out (deep sleep drops the USB
port); do it by hand. The X3 driver logs each waveform (`X3_DRF_fast`, `X3_DRF_onepass`, `X3_DRF_half`,
`X3_DRF_full`, `X3_PON`, `X3_POF`), so the logs of the two builds can be compared refresh by refresh.

```text
state
check:activity=Home
cmd:GET:fadingFix
cmd:GET:onePassTextAa
cmd:GET:refreshFrequencyPages
# Home -> the selected book -> three pages on, three back
cmd:BTN:CONFIRM
idle:60000
state
cmd:BTN:RIGHT
idle:30000
wait:2
cmd:BTN:RIGHT
idle:30000
wait:2
cmd:BTN:RIGHT
idle:30000
wait:2
cmd:BTN:LEFT
idle:30000
cmd:BTN:LEFT
idle:30000
cmd:BTN:LEFT
idle:30000
state
# reader -> Home (the armed HALF), Home -> Settings -> Home (FAST both ways)
cmd:ACT:HOME
idle:20000
state
cmd:ACT:SETTINGS
idle:20000
cmd:BTN:BACK
idle:20000
state
check:activity=Home
```

## State at hand-over (2026-11-29, evening)

- The X3 is back on the owner's app0 (11-27 build). The Bluetooth session restored otadata and NVS and verified the
  card files and `GET:*`. `fadingFix` is 0, as the owner left it.
- Separate, not part of this report: on `feat/ble-c3-radio`, `takePool()` overwrites the reader's pre-rendered next
  page (it synced the write buffer without clearing `preRenderedPage.ready`). Fixed in PR #963: it and
  `CMD:LEND:STANDING` now call `activityManager.prepareFramebufferForCapture()` after the sync, as the screenshot does,
  checked on the X3. After that check the X3 went back to the owner's firmware, with NVS, otadata, card and settings
  checked identical.
