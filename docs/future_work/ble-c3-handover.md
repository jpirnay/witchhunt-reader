# Bluetooth remotes on the X3 and X4: handover (2026-11-30)

For whoever continues step 7 of [ble-keyboards.md](ble-keyboards.md) (the C3) on another machine. That machine has the
repo, and may have the X3 and the owner's Free2. It does not have the first machine's device backups, test drivers,
logs or session notes. Line numbers are on master `a7581c28a` (SDK pin `2dcb3f95`).

## Where it stands

- Merged: the S3 steps 1-4 (#953, #955, #956, #957), learned keys (#961), the C3 core build (#960), the standing lend
  (#962) and the radio on the C3 (#963, merged 2026-11-30). No Bluetooth PR is open.
- On the C3 the radio is in the `default` dev env only (`[ble_c3]`, `platformio.ini:479`, used at `:520-525`). The
  release envs `gh_release`, `gh_release_rc` and `slim` have no Bluetooth, and neither do the S3 release envs.
- Tested on a device: the X3 with the Free2, 2026-11-29 (the results are in step 7.3 of the plan). Nobody has run it on
  an X4.
- The X3 was given back as it was before the test: the owner's firmware in app0 and otadata on app0, the card files,
  `GET:*` and the NVS checked identical. No X3 restore is owed.
- The X3 ghosting report of 2026-11-29 is a separate thread: branch `docs/x3-ghosting-handover`
  (`docs/future_work/x3-ghosting.md` there). The radio is not in the build the report is about.

## Next steps

In the plan's order. Each one is a PR against master, tested on the X3, with the X4 built.

1. **7.4: the radio back sooner after a build.** After a reclaim, the radio starts again only once the block has been
   home for `kPoolSettleMs` = 3 s (`src/BleRadioPolicy.h:104`, checked in `service()`, `src/BleRadio.cpp:572-610`).
   Then the start takes 17-49 ms and the Free2 relinks in about 3.7 s. That gives 10.5 s from the press to the link
   for a chapter built on a turn; two presses were lost in that gap. A reopened book relinked 8-14 s after the open.
   The plan's aim is a restart once the page is on the glass. The 3 s is E3's choice (`spike/ble-c3-rebuild-gate`):
   nothing measured here shows that a shorter settle fails or holds.
2. **7.5: the radio stopped for every Wi-Fi session on the C3.** Today a background KOReader sync asks
   `KOReaderAutoSync::heapAllowsBackgroundSession` (`src/activities/reader/KOReaderAutoSync.cpp:166-186`). It yields
   the radio when the session's floor, 67,584 B free (`src/network/WifiSessionVerdict.h:20`), does not fit. The X3
   has 45.9 KB free with the radio up, below that floor, so it should yield every time. Not run on any C3: a sync
   with the radio up, whether it fits after the yield, the radio coming back after it, and the Wi-Fi trim's reclaim
   (`src/activities/NetworkMemoryTrim.cpp:15`). The step makes the stop unconditional on the C3 instead of resting on
   the heap figure.
3. **7.6: the owner's X4 run.** The X4 runs the same `default` binary. The lend seeds RED before it goes
   (`renderer.syncRedRamFromFrameBuffer()`, `src/BleRadio.cpp:191`), and the X4 refreshes single-buffer FAST while the
   block is lent. Neither path has run. Its secondary is 48,000 B, against the X3's 52,272; the pool peaked at
   34,316 B on the X3. Things to check:
   - turns, menus and sleep with the radio up, for ghosting;
   - the pool fields of `CMD:BLE`;
   - the reader's free heap and its largest block.

   The owner decided on 2026-11-29 that the X4 stays in scope until this run says otherwise.
4. **7.7: the release envs.** This needs the owner's decision. With the radio, `default` is 6,420,471 B: 98.0 % of
   the 6,553,600 B app slot, 133 KB left. The C3's map pages go from 92 to 98, so the font cache gets six fewer. A
   soak with real remotes comes first (plan step 5).
5. **Not tested yet:** the IDF warns that the flash-only controller may misbehave during a flash erase. No one has
   tested a linked remote during a flash-area write (the font cache, the language slot) or an OTA.

Owner decisions that bear on this:

- On Wi-Fi screens (File Transfer, OPDS, updates) no remote is needed, and the radio stops there.
- KOReader syncs against the owner's server, with any test book, are approved. Never write the KOReader credential
  file.
- If an unknown board shows up on USB, leave it alone.
- Ask before opening a PR; pushing a branch to `origin` needs no asking.

## Device tests on the X3

The rules come from incidents on this X3 (writing over the owner's firmware, books evicted from the recent list):

- **Never write app0.** It holds the owner's firmware.
  - Before each flash, read otadata (`read-flash 0xe000 0x2000`) and compare it with the saved copy. If it differs,
    the owner has flashed the device. Stop, and find out what each slot holds (`verify-flash <slot> <image>` gives
    the chip's own MD5).
  - Put the test build in app1 (0x650000). Write it and an otadata record for app1 in one esptool call:
    `--chip esp32c3 --before default-reset --after hard-reset write-flash 0xe000 otadata-app1.bin 0x650000 fw.bin`.
    Separate calls leave the C3 in the ROM loader or asleep.
  - The app1 record: seq = the current seq + 1, crc = `zlib.crc32(struct.pack('<I', seq), 0xFFFFFFFF)`, written in
    the other otadata sector. The slot that boots is (seq - 1) % 2.
  - Going back is one write of the saved otadata.
- **Back up what the test touches, not the whole card.**
  - The card files: `settings.json`, `state.json`, `recent.bin`, `recent-books.bin`, `reading-stats.bin`,
    `home.json`, `home_carousel_cache.bin`, `global_bookmarks.bin`, and the progress file of the open book and of the
    test book.
  - A `cmd:GET:*` dump.
  - The NVS (`read-flash 0x9000 0x5000`), which holds the Bluetooth bonds and the Wi-Fi networks.
  - If `state.json` has `lastSleepFromReader`, any reset reopens that book. Save its progress before the first reset.
  - Afterwards, put the files back and write the NVS and otadata in one call. Then compare everything.
- **Test book:** `/test/moby-dick.epub` on the card. Serial driver: `tools/devctl.py`. Commands:
  `docs/serial-test-api.md` (`CMD:BLE` with the pool fields, `CMD:LEND`).
- **Lessons from 2026-11-29:**
  - The X3's NVS holds an old Free2 bond from the E2 spike. The restore put it back, so forget every saved remote
    before pairing again.
  - The Free2 advertises as "Free2-M". The owner puts it in pairing mode (light 1 flashing, 3 minutes).
  - The key the owner calls forward sends Page Back (button 7). Cue presses as "the key you pressed last", not by
    direction.
  - `ACT:READER @N` and `STATE`'s spine are 1-based; the logs are 0-based.
  - Do not open a book straight from `CMD:SLEEP:SCREEN`. The sleep screen keeps a frame-sized block, and the open hits
    the heap-recovery restart (a test path; a real sleep ends in a restart).
  - Let the driver wait for the firmware's log lines (a press, a link, a reclaim), not for fixed windows.
- **The first machine's drivers:** `radio_test.py`, `radio_test2.py` (pyserial: holds the port, timestamps every
  line, cues the owner) and `flash_x3.sh` (the otadata gate above), with the logs. They are in
  `~/.local/state/witchhunt-device-backups/2026-11-29-x3-radio/`. That folder also holds the owner's card files and
  NVS, with the Wi-Fi and KOReader credentials. Copy it privately, never into the repo.

## Building on the other machine

- **Pin the penv as CI does.** CI pins pioarduino 6.1.19 for the outer core and for the penv inside
  `~/.platformio` (`.github/workflows/ci.yml:79` and `:88-102`). Without the second pin, the C3's nested core rebuild
  fails with `No module named 'SCons.Tool.FortranCommon'`.
  ```bash
  pio pkg install -e default
  ~/.platformio/penv/bin/python -m pip install "pioarduino==6.1.19"
  ```
- **The first `default` build rebuilds the C3 core**, which takes a while (`docs/design/c3-core-rebuild.md`).
  `scripts/check_bt_osi.py` stops the build if the IDF's controller table no longer has the layout the pool patches.
- **Keep the rebuilt C3 core in a core directory of its own** if the machine also builds older branches. Otherwise
  each older C3 build reinstalls the framework, about 1 GB. On the first machine that was
  `PLATFORMIO_CORE_DIR=~/.platformio-ble-c3` for the C3 envs and `~/.platformio-pr1` for the S3 envs.
  - Switching the core directory between envs in one worktree wipes `.pio/build`. Build the C3 env last before you
    take its firmware.
- **Sizes:** compare with a master build in the same worktree. The same code built in two worktrees differs by a few
  hundred bytes.

## Branches

- Spikes, never merged, kept for their measurement docs: `spike/ble-c3-rebuild-gate` (E1-E3), `spike/ble-s3-probe`,
  `chore/ble-c3-spike`.
- Merged; they can be deleted: `feat/ble-c3-radio`, `feat/hal-standing-lend`, `feat/ble-learned-keys`,
  `chore/ble-c3-core`, `docs/ble-plan-status`. The first machine's local-only branches hold nothing that is not on
  master or in a spike.
