# Testing and Debugging

CrossPoint runs on real hardware, so debugging usually combines local build checks, host-side tests and on-device logs.

## Local checks

Make sure `clang-format` 21+ is installed and available in `PATH` before running the formatting step.
If needed, see [Getting Started](./getting-started.md).

```sh
./bin/clang-format-fix
pio check --fail-on-defect low --fail-on-defect medium --fail-on-defect high
pio run
```

## Host tests

Parsing, layout, cache and most non-UI code is covered by GoogleTest suites in `test/`, built with CMake and run on the development machine. CI runs them on every push and pull request (`.github/workflows/ci.yml`, the host test job):

```sh
cmake -S test -B build/test -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/test
ctest --test-dir build/test --output-on-failure -j
```

Any build directory works; `test/build` is a common local choice, and every `build*/` directory is git-ignored. If `ccache` is installed the build uses it, which makes switching branches cheap. To iterate from inside one:

```sh
cd test/build
cmake --build . -j 8
ctest -j 8 --output-on-failure
ctest -R EpubPipeline          # one suite by name
cmake --build . --target LibraryIndexTest && ./library_index/LibraryIndexTest   # build and run one executable
```

A suite lives in its own directory under `test/` and is registered by an `add_subdirectory()` line in `test/CMakeLists.txt`; a new suite needs both. GoogleTest is fetched on the first configure. `test/README` has the offline KOReader sync checks, which the host toolchain cannot build.

**Adding a test.** A test costs compile time more than run time, so keep the suite from outgrowing the code it covers:

- Put a test in the suite that already covers the code. A new directory is another executable to compile and link; start one only for code no suite reaches.
- Cases of one shape go in one table-driven test, not one `TEST` each.
- A fix adds the test that fails without it, not one per step of the investigation.
- Pin behaviour, not wording or tuning. Leave out log lines and tuned pixel values; pin a value only when it is the contract, as in a file format.

**On Windows**, build and run from Git Bash with the MSYS2 UCRT64 toolchain (`C:\msys64\ucrt64\bin`) on `PATH`, not from PowerShell: the compiler there depends on DLLs from that directory and fails silently without them. The test executables link their C++ runtime statically, so they run whatever else is on `PATH`. `epub_build_inventory` runs here too; when Python does not find `addr2line`, give `inventory_report.py` MSYS2's in `ADDR2LINE` (`C:/msys64/ucrt64/bin/addr2line.exe`).

**Hand-run tools.** `epub_build_inventory`, `epub_pipeline_dump_noheap`, `ot_shape_cli`, `ot_shaper_probe` and `EpubParserBenchmark` are not tests, so the default build leaves them out. Ask for one by name: `cmake --build build/test --target ot_shape_cli`.

**Golden files.** `EpubPipelineTest` compares a layout dump of every book in `test/epubs` against `test/epub_pipeline/goldens`. When a change is meant to move layout, regenerate them and say why in the commit:

```sh
UPDATE_GOLDENS=1 ctest -R EpubPipeline
```

When a change should move layout but not content, compare word streams rather than whole goldens: take the `t=` field of every `W x=… s=… z=… t=…` record in the dump, in order, before and after the change. Redirect stderr to a separate file first; an interleaved `BENCHMARK` line can split a record. The dump covers table cells too, in row order, so the word stream stays the same when a table switches between grid and paragraph layout. It does not cover anchors; `AnchorMapTest` and `AnchorPageAccuracyTest` do.

`HeapPeakRegression` guards the heap peak of a section build; see the next section.

## Measuring memory

[Memory Allocation Strategy §7](../memory-allocation-strategy.md#7-measuring-memory) explains what each tool and log line measures. To reproduce a measurement:

**On the host**, from the repository root, with `B` set to your host build directory:

```sh
B=build/test
WH_HOST_STDIO_UNBUFFERED=1 $B/epub_pipeline/epub_pipeline_dump book.epub /tmp/cache-a --bench > dump.txt 2> bench.txt
WH_HOST_STDIO_UNBUFFERED=1 $B/epub_pipeline/epub_pipeline_dump book.epub /tmp/cache-b --bench --arena=52272 > dump.txt 2> bench.txt
```

The first run models a build with nothing lent, the second a build in the X3's borrowed framebuffer (use 48000 for the X4). Use an empty cache directory for a cold build. Host tests build at `-O1`; for timings worth comparing, configure a separate build directory with `-DHOST_TEST_OPT=-O3`. `bench.txt` has the per-spine times, `heap_peak`, the allocation size histogram and the largest allocation sites. `test/epub_pipeline/run_baseline.sh $B/epub_pipeline/epub_pipeline_dump` tabulates time and peak heap over the whole corpus. `epub_pipeline_dump_noheap` is the same tool without the heap tracker, for when only the layout dump is needed. With `--arena` the book is opened with the lent region too (`Epub::load(..., scratch)`), as `ReaderActivity::loadEpub` does when it has one: book open's scratch (the spine table, the zip lookup, the CSS cache compile, the TOC pass, the book.bin build) comes from the region, and content.opf's SAX state stays on the heap, as on the device. A small book's arena figure can therefore still be book open's, not the build's.

`ctest -R HeapPeakRegression` checks 13 fixtures in both modes against `test/epub_pipeline/heap_peak_baseline.txt`. When a change lowers or raises a peak on purpose, re-baseline and explain it in the commit:

```sh
UPDATE_HEAP_BASELINE=1 ctest --test-dir $B -R HeapPeakRegression
```

The check lets every change add up to 8 KB, so many small rises pass it one by one. The note behind each figure in the file is the last release's: before a release, renew the figures, compare them with these notes and explain what rose, then put the new release's figures into the notes. Take the figures from CI (Linux), since they shift by a few hundred bytes with the toolchain.

A pull request's allocation counts, before and after, are in the summary of its CI job `alloc-counts`. To get the same table locally, give `test/epub_pipeline/alloc_count_report.py` the base's dump tool (or `-`), the change's, and the `test` directory:

```sh
python3 test/epub_pipeline/alloc_count_report.py build-base/test/epub_pipeline/epub_pipeline_dump $B/epub_pipeline/epub_pipeline_dump test
```

For a site-by-site inventory of one build:

```sh
cmake --build $B --target epub_build_inventory
$B/epub_pipeline/epub_build_inventory book.epub /tmp/cache-c /tmp/inventory --arena=52272 --spines=3
python3 test/epub_pipeline/inventory_report.py $B/epub_pipeline/epub_build_inventory /tmp/inventory/spine_3.txt > report.md
```

**On a device**, flash `env:default` and read the `[MEM]`, `Reader mem[...]`, `FBUF` and `createSectionFile ... arena:` lines from the serial log. For a deeper trace, define a local env in `platformio.local.ini`, which is git-ignored and loaded through `extra_configs`. Name the build in `CROSSPOINT_VERSION`, which the boot log echoes; `scripts/git_branch.py` supplies it only for `env:default` and the `*_gh_release_rc` envs, so any other env sets it itself:

```ini
[env:memtrace]
extends = base, firmware_tuned
build_flags =
  ${c3.build_flags}
  -DCROSSPOINT_VERSION=\"${crosspoint.version}-memtrace\"
  -DENABLE_SERIAL_LOG
  -DLOG_LEVEL=2
  -DSCT_HEAP_TRACE=1
```

Then `pio run -e memtrace --target upload`. `SCT_HEAP_TRACE=1` adds a heap and arena line per page of every section build, `HEAP_GATE_TRACE=1` makes every reader heap gate print its arithmetic, and `EHP_FORCE_BLOCKING_BUILD` pins every section to the blocking build so two runs take the same path. To compare two firmware variants, clear the book's cache before each run and compare changes across one step of a run rather than end-to-end values: the heap a run starts from varies more than many effects being measured.

## Flash and monitor

Flash firmware:

```sh
pio run --target upload
```

To write an image that is already built without PlatformIO re-scanning the project first, use `bin/flash` (bash, including Git Bash) or `bin\flash.ps1` (PowerShell). Both call esptool on `.pio/build/<env>/` directly, warn when sources are newer than the image, and keep retrying until the device appears, so you can start the script and then wake the device:

```sh
./bin/flash                     # env "default"
./bin/flash -e x4pro -p COM6    # another env, a named port (or set FLASH_PORT)
./bin/flash -a                  # app image only; bootloader and partition table untouched
./bin/flash -f saved.bin        # flash this app image instead of the env's firmware.bin
./bin/flash -n                  # print the esptool command and exit
./bin/flash -d x4pro            # a board named in bin/devices.local: its env and its port (bash on Linux)
./bin/flash -l                  # the boards in bin/devices.local, and where each is attached
```

With `-f`, the bootloader and partition table still come from the env's build directory; if it has none, the script writes the app alone and says so. `-w SECONDS` sets how long it waits for the device (0 fails at once). Like a PlatformIO upload, the scripts leave the NVS partition, and with it the settings, alone.

With several boards plugged in, name each once in `bin/devices.local` (kept out of git): one line per board with a name, its PlatformIO environment, and the serial number its USB port reports. An ESP32-C3 or S3 on its own USB reports the chip's MAC:

```text
# name   environment   serial
x4pro    x4pro         B8:1F:3F:D6:A6:FC
picco    picco_stock   9C:96:D5:E1:D8:2C
```

`bin/flash -d <name>` then takes that environment and finds the port as the `/dev/serial/by-id` link naming the serial, so it stays right when boards are swapped or replugged, and waits for it as for any device. `-e` and `-p` still win over the file. `bin\flash.ps1` has no `-d` yet.

`bin/flash` reads the offsets from the env's partition table. For an env built for a board's stock table (`picco_stock`) it writes only otadata and the app, at that table's offsets, as its PlatformIO upload does (`scripts/stock_table_upload.py`). `bin\flash.ps1` still writes every env as ours: do not use it for `picco_stock`.

Open serial monitor:

```sh
pio device monitor
```

Optional enhanced monitor:

```sh
python3 -m pip install pyserial colorama matplotlib
python3 scripts/debugging_monitor.py
```

## A reader whose USB port gives no log

Some X4s are sold with a locked chip: no serial link, no upload over USB. Such a reader takes an image from the card
(Settings > System > System Update), and two builds write the debug log there:

```sh
pio run -e gh_release_cardlog    # the release build, with debug lines, and the log on the card
pio run -e default_netapi        # the same log, and the serial test API over Wi-Fi
```

Each boot gets a file of its own, `/logs/log-00001.txt` and up, and the last 20 stay (`src/CardLog.h`). The lines are
those of the serial log, from the first one of the boot on. They go to the card every two seconds, so the last ones
before a crash are missing: see `/crash_report.txt` for those. A Wi-Fi screen on the X4 and X3 ends in a restart, so it
takes two files. The log names networks, accounts and books, but no passwords; read it before you pass it on.

`default_netapi` also copies the reader's bootloader and partition table to `/logs/bootloader.bin` once, and logs what
the bootloader made of the update (`[BLDR] Boot record`): `state 1` on the first start after an update says that it
falls back to the old firmware should a new one not start, `state 0` that it does not. It only reads the flash.

Such a reader cannot be rescued over USB. Try an image on an X3 or an unlocked X4 first (they run the same one), and
keep a release image on the card to go back to. The commands over Wi-Fi are in
[Serial Test API](../serial-test-api.md#over-the-network).

## Drive the device from a script

The firmware answers serial commands that press buttons, open screens and books, read and change
settings, wait until drawing and background work are done, report what is on screen and take
screenshots. `tools/devctl.py` runs them as steps:

```sh
python3 tools/devctl.py --log run.log cmd:ACT:HOME idle state shot:home.png
```

See [Serial Test API](../serial-test-api.md) for every command, the screenshot format and a worked
session.

## Test release workflows locally with `act`

Use [`act`](https://github.com/nektos/act) to dry-run the release workflows
after modifying them. Running locally with `act` is faster and more iterative
than pushing commits to GitHub and waiting for Actions to run. It will test the
entire workflow, including job conditions and release-notes generation, without
actually publishing releases or uploading assets.

For this repository, local `act` runs simulate different GitHub event types for
the two release workflows:

- `release.yml` is exercised with a simulated `release` event whose action is
  `published`
- `release_candidate.yml` is exercised with a simulated `push` event on
  a `release/**` branch

### What local `act` runs validate

Local runs are useful for validating:

- workflow wiring and job conditions
- PlatformIO release builds
- the full-install images (`full-install-<board>.bin`, `scripts/full_install_image.py`), each checked
  against its sources
- the web flasher's site (`scripts/stage_flasher_site.py`)
- release-notes generation via `scripts/generate_release_notes.py` (`release_candidate.yml`)

Local `act` runs do **not** publish GitHub releases, upload release assets or
deploy the web flasher to GitHub Pages. Those steps are skipped when `ACT=true`,
so final release publication still requires a real GitHub Actions run.

Without `act`, the same checks run against a local build:

```sh
pio run -e gh_release
cp .pio/build/gh_release/firmware.bin /tmp/firmware.bin
python3 scripts/patch_min_chip_rev.py /tmp/firmware.bin
python3 scripts/full_install_image.py .pio/build/gh_release --app /tmp/firmware.bin --out /tmp/full-install-x3x4.bin
```

To try the flasher, stage a folder of release assets with
`scripts/stage_flasher_site.py --assets <dir> --out <site> --tag test` (add `--prerelease` to see it listed as one),
or the releases the published site offers with `--github jpirnay/witchhunt-reader` (needs `gh`, downloads about
200 MB), and serve it with `python3 -m http.server --bind 127.0.0.1` from `<site>` (WebSerial needs `localhost` or
HTTPS). `?release=<tag>` in the address opens a release other than the latest.

A release publishes per board `firmware*.bin` (the app; OTA and SD updates), `full-install-<board>.bin` (from 0x0)
and one `web-<hash>.bin`. Every published release, pre-releases included, then deploys the flasher to GitHub Pages
(`deploy_flasher.yml`): the page from master with the last five full releases and the pre-releases published after
the newest of them, downloaded from their release pages. The page selects the newest full release and lists
pre-releases only under **Show pre-releases**. To redeploy between releases (a change to `flasher/` on master, or a
release deleted), run "Deploy Flasher" by hand on master. Do not re-run the `deploy-flasher` job of the run of 2.53
or an older release: that is the old job, which stages its own release alone (`--assets`); the script refuses
`--assets` inside GitHub Actions for this reason. Under `act` the site is staged from the published releases, not from
the run's build.

### Prerequisites

- `act` installed locally
- Docker available and running
  - Podman will most likely also work. Ensure the rootless user socket is
    configured and set `DOCKER_HOST` to its path (e.g.
    `export DOCKER_HOST=unix:///run/user/1000/podman/podman.sock`).
- `gh` CLI authenticated (`gh auth status`)
- event payload files in `.github/act/`

Included payload files:

- `.github/act/release-published.json` to simulate the `release.published` event
  used by `release.yml`
- `.github/act/release-candidate-push.json` to simulate the branch-push event
  used by `release_candidate.yml`

### Provide `GITHUB_TOKEN` safely

Release-notes generation expects `GITHUB_TOKEN`. Prefer exporting it from `gh`
instead of pasting a token directly into shell history:

```sh
export GITHUB_TOKEN="$(gh auth token)"
```

Then pass it to `act` by name:

```sh
act ... -s GITHUB_TOKEN
```

Unset it when finished:

```sh
unset GITHUB_TOKEN
```

### Run the stable release workflow locally

```sh
act release \
  -W .github/workflows/release.yml \
  -e .github/act/release-published.json \
  -s GITHUB_TOKEN
```

### Run the release-candidate workflow locally

```sh
act push \
  -W .github/workflows/release_candidate.yml \
  -e .github/act/release-candidate-push.json \
  -s GITHUB_TOKEN
```

### What still needs a real GitHub run

After a local `act` pass, a real GitHub Actions run is still required to verify:

- GitHub release creation
- asset upload
- workflow permissions and repository-token behavior
- the exact GitHub-hosted runner environment

## Useful bug report contents

- Firmware version and build environment
- Exact steps to reproduce
- Expected vs actual behavior
- Serial logs from boot through failure
- Whether issue reproduces after clearing `.crosspoint/` cache on SD card

## Common troubleshooting references

- [User Guide troubleshooting section](../user-guide/troubleshooting-and-limitations.md#troubleshooting--recovery)
- [Webserver troubleshooting](../troubleshooting.md)
