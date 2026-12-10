# Bluetooth remotes on the X3 and X4: handover (2026-11-30)

For whoever continues step 7 of [ble-keyboards.md](ble-keyboards.md) (the C3) on another machine. That machine has the
repo, and may have the X3 and the owner's Free2. It does not have the first machine's device backups, test drivers,
logs or session notes. Line numbers are on master `a7581c28a` (SDK pin `2dcb3f95`).

## Where it stands

- Merged: the S3 steps 1-4 (#953, #955, #956, #957), learned keys (#961), the C3 core build (#960), the standing lend
  (#962), the radio on the C3 (#963), its restart once the page is up (#964, step 7.4), the radio off for Wi-Fi
  (#965, step 7.5), and all S3 + C3 release envs (#1036, steps 5 and 7.7).
- The radio is in every dev and release env (`[ble_c3]` for `default`, `gh_release` and `gh_release_rc`; `[ble_s3]` for
  all S3 dev and release envs). `slim`, a measurement build, has none.
- Tested on a device: the X3 with the Free2, 2026-11-29 and 2026-11-30 (steps 7.3-7.5 of the plan), and the owner's X4,
  2026-11-30 (step 7.6: passed).
- Both boards keep #964's CI build, as the owner asked: in app1, otadata on app1, the owner's earlier firmware still in
  app0 (the X3: a dev build; the X4: a release build), #964's web bundle on the card. On both the card files were put
  back and checked identical, `GET:*` too (on the X3 but for the two Bluetooth rows its old build lacked, both off).
  The NVS was not put back: the X3's saved copy holds a stale Free2 bond. The Free2 was paired with the X4 last, so
  the X3 may need it paired again.
- The X3 ghosting report of 2026-11-29 is a separate thread: branch `docs/x3-ghosting-handover`
  (`docs/future_work/x3-ghosting.md` there). The radio is not in the build the report is about.

## Next steps

In the plan's order. Each one is a PR against master, tested on the X3, with the X4 built.

1. **7.4: the radio back sooner after a build: #964.** The radio starts once the block is home and the screen has
   settled (the page and its gray on the panel), with the 3 s as a fallback; a book's open restarts the wait. X3, a
   press into an unbuilt chapter: radio on at +5.1-5.2 s (7.3 s before), linked by +8.6-9.0 s (10.5 s before). Left:
   the 1.1 s the start waits for the page's redraw and gray (starting before the gray would leave that page without
   it), and the Free2's own relink, 4-7.4 s.
2. **7.5: the radio stopped for every Wi-Fi session on the C3: #965, merged.** What this list said before was wrong: the
   background KOReader sync and its radio yield (`KOReaderAutoSync::heapAllowsBackgroundSession`) are compiled only
   where `CROSSPOINT_KOREADER_AUTOSYNC` is, the S3s with PSRAM. Every Wi-Fi session on the C3 is a screen's, trims
   first (the reclaim stops the radio) and restarts after. The step makes the stop the radio's own rule
   (`BleRadioPolicy::runsBesideWifi`). Measured on the X3 with a KOReader sync from a book: the radio off 2.4 s before
   Wi-Fi, back 4.7 s after the restart; the Free2 slept after ~70 s cut off and needed a key press, which still arrived.
3. **7.6: the owner's X4 run: passed** (step 7.6 of the plan has the figures). No ghosting on turns, menus, a new
   chapter, sleep or wake; pool peak 34,316 B of the 48,000 B block; the reader 58.7 KB free, 53.2 KB largest with the
   radio up after a fresh boot.
   - **Open from it (the owner):** after a chapter crossing the remote is deaf until the whole chapter is built and
     relinked (13.9 s for 214 pages), with the first page readable after 0.64 s and no sign on screen. The owner
     leans to a sign that the chapter is still being indexed rather than one that the remote is paused; the plan's
     "Open from the X4 run" says what such a sign has to settle.
4. **7.7: the release envs: merged (#1036).** Following the owner's decision of 2026-11-30 ("every test we ran seems
   to be okay"), every release env links the radio its dev env links (`[ble_c3]` in `gh_release`/`gh_release_rc` and
   `[ble_s3]` in all S3 release envs). `default` with the radio was 6,420,227 B on CI: 98.0 % of the 6,553,600 B app
   slot; the C3's map pages went from 92 to 98 with it, so the font cache had six fewer. Link-time optimisation
   (`docs/design/lto.md`) gave four back: `default` 6,156,737 B (93.9 %), 94 map pages. CI builds no release env on a
   pull request: the release candidate build is the first to build them all.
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
  - On 2026-11-29 the key the owner calls forward sent Page Back (button 7); paired afresh on 2026-11-30 (no taught
    keys, Swap Remote Keys off) it sent Page Forward (button 8). Read the button from the log (`remote presses
    button N`, 7 Page Back, 8 Page Forward) before cueing a direction.
  - `ACT:READER @N` and `STATE`'s spine are 1-based; the logs are 0-based.
  - Do not open a book straight from `CMD:SLEEP:SCREEN`. The sleep screen keeps a frame-sized block, and the open hits
    the heap-recovery restart (a test path; a real sleep ends in a restart).
  - Let the driver wait for the firmware's log lines (a press, a link, a reclaim), not for fixed windows.
- **The first machine's drivers:** `radio_test.py`, `radio_test2.py` (pyserial: holds the port, timestamps every
  line, cues the owner) and `flash_x3.sh` (the otadata gate above), with the logs. They are in
  `~/.local/state/witchhunt-device-backups/2026-11-29-x3-radio/`. That folder also holds the owner's card files and
  NVS, with the Wi-Fi and KOReader credentials. Copy it privately, never into the repo.
- **The Windows machine's drivers** (the 7.4 run): `serlog.py` (holds the port, timestamps every line, sends what is
  appended to a command file, polls `CMD:BLE` on request), `ask.py` (a command and its reply through it),
  `flash_app1.sh` (the otadata gate, then otadata and app1 in one call), `ota.py` (reads otadata, writes the app1
  record) and `bookhash.py` (a book's `epub_<hash>` folder), with the logs and the backups, in
  `~/.local/state/witchhunt-device-backups/2026-11-30-x3-radio-74/` there. The same privacy applies. The X4 run's
  copies, logs and backups (and the 7.5 run's X3 log): `2026-11-30-x4-radio-76/` beside it.
  - `serlog.py` does not reopen the port: after a deep sleep it loops on read errors and ignores its command file.
    Stop it before a sleep and start it again after the wake.
- **The X4** (the owner's reading device; on COM4 on the Windows machine, 2026-11-30): the same rules as the X3, the
  test build in app1 beside the owner's release build in app0. A release build has no `FS`: back up the card files
  with the test build, right after its first boot. Its card has no `/test/moby-dick.epub`; the run used
  `/test/The Anarchy - Dalrymple, William.epub` at `@30%` (its early spine items are one-page front matter).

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
- **A C3 core rebuilt on Windows matches CI's** but for three empty lines in a comment of its `esp32c3/ld/sections.ld`
  (its `sdkconfig.h` has CRLF line ends; `docs/design/c3-core-rebuild.md`, "Working with it"). The IRAM budget check
  leaves empty lines out of its hash since 2026-12-01; before that, `scripts/iram_budget.py` stopped every Windows C3
  link. `tools/iram-budget/gen_sections_ld.py` runs on Windows too (from a venv, `fetch_idf.sh` in Git Bash).

## Branches

- Spikes, never merged, kept for their measurement docs: `spike/ble-c3-rebuild-gate` (E1-E3), `spike/ble-s3-probe`,
  `chore/ble-c3-spike`.
- Merged; they can be deleted: `feat/ble-c3-radio`, `feat/hal-standing-lend`, `feat/ble-learned-keys`,
  `chore/ble-c3-core`, `docs/ble-plan-status`. The first machine's local-only branches hold nothing that is not on
  master or in a spike.
