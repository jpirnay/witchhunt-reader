# Getting Started

This guide helps you build and run CrossPoint locally.

## Prerequisites

- PlatformIO Core (`pio`) 6.2.0 or later, or VS Code with a PlatformIO extension that brings it: the platform refuses an
  older core. CI uses pioarduino's 6.2.2 (`pip install https://github.com/pioarduino/platformio-core/archive/refs/tags/v6.2.2.zip`)
- Python 3.10+ (the build hook `scripts/git_branch.py` needs it)
- `clang-format` 21+ in your `PATH` (CI uses clang-format 21)
- Node.js, then `npm ci` once in the repository root (recommended): it installs terser, which `scripts/build_html.py` uses to minify the embedded web pages' JavaScript. Without it the build still succeeds, prints `terser not found`, and the pages come out larger than a release build's
- USB-C cable
- A supported device for hardware testing: Xteink X3 or X4, Xteink X4 Pro, LilyGo T5S3, Murphy M3 or Onyx BOOX Picco (see [Board Support](./board-support.md))

If `./bin/clang-format-fix` fails with either of these errors, install clang-format 21:

- `clang-format: No such file or directory`
- `.clang-format: error: unknown key 'AlignFunctionDeclarations'`

Examples:

```sh
# Debian/Ubuntu (try this first)
sudo apt-get update && sudo apt-get install -y clang-format-21

# If the package is unavailable, add LLVM apt repo and retry
wget https://apt.llvm.org/llvm.sh
chmod +x llvm.sh
sudo ./llvm.sh 21
sudo apt-get update
sudo apt-get install -y clang-format-21

# macOS (Homebrew)
brew install clang-format
```

Then verify:

```sh
clang-format-21 --version
```

The reported major version must be 21 or newer.

## Clone and initialize

```sh
git clone --recursive https://github.com/jpirnay/witchhunt-reader
cd witchhunt-reader
```

The `freeink-sdk` submodule points at our SDK fork, `https://github.com/jpirnay/freeink-sdk` (branch `witchhunt`, see `.gitmodules`). A build against the upstream `Free-Ink/freeink-sdk` main does not compile. SDK commits land on `witchhunt` before a pin reaches master; CI fails such a pin on master (`scripts/check_sdk_pin.sh`). In a pull request, a pin that a pushed fork branch holds passes with a warning: fast-forward or merge `witchhunt` to it before the pull request merges.

If you already cloned without submodules:

```sh
git submodule update --init --recursive
```

Enable the repository-managed Git hooks (required once per clone):

```sh
git config core.hooksPath .githooks
chmod +x .githooks/pre-commit
```

The pre-commit hook formats the changed C++ files. It also refuses a commit that would set the `freeink-sdk` pin back, which happens when the folder was not updated after a merge, a pull or a branch switch. Its message gives the two commands that put it right. If the SDK is meant to go back, commit with `SDK_PIN_BACK=1 git commit`.

## Build

```sh
pio run                  # default env, Xteink X3 and X4
pio run -e x4pro         # Xteink X4 Pro
pio run -e lilygo_t5s3   # LilyGo T5S3
```

Environments in `platformio.ini`:

| Board | Development | Release | Release candidate |
|---|---|---|---|
| X3 and X4 (ESP32-C3, one binary) | `default` | `gh_release` | `gh_release_rc` |
| X4 Pro (ESP32-S3) | `x4pro` | `x4pro_gh_release` | `x4pro_gh_release_rc` |
| LilyGo T5S3 (ESP32-S3) | `lilygo_t5s3` | `lilygo_gh_release` | `lilygo_gh_release_rc` |
| Murphy M3 (ESP32-S3) | `murphy` | `murphy_gh_release` | `murphy_gh_release_rc` |
| BOOX Picco (ESP32-S3) | `picco` (`picco_stock` for Onyx's partition table) | `picco_gh_release` | `picco_gh_release_rc` |
| X4 Classic (ESP32-S3) | `x4c` | `x4c_gh_release` | `x4c_gh_release_rc` |
| Seeed reTerminal Sticky (ESP32-S3, experimental) | `sticky` | `sticky_gh_release` | `sticky_gh_release_rc` |
| EEGO Reader A4 (ESP32-S3) | `eego_a4` | `eego_a4_gh_release` | `eego_a4_gh_release_rc` |

Six more C3 environments are for measurement, not for daily use: `slim` is a release-style build with serial logging compiled out, and `bench` and `bench_font` flash a standalone benchmark that prints timings over serial (no SD card needed). `bench_glyph_store` is a self-test of the TTF glyph store on the real `spiffs` partition; it erases the `.cpfont` flash cache, which the reader copies back from the SD card the next time it needs it. `bench_ttf_raster` embeds 8 test fonts — Source Serif 4 Caption Regular (the built-in Serif's source), three `NotoSansJP` fixtures (CFF with and without subroutines, and TrueType), and the Devanagari, Bengali, Arabic and Myanmar book subsets — renders their glyphs with the TTF engine, and checks its output hashes against the host tests. `bench_crypto` is a cache-cipher micro-benchmark comparing ChaCha20 and AES-CTR on the C3 for encrypted book caches.

`default` takes its version (`CROSSPOINT_VERSION`) from the current branch, and the `*_gh_release_rc` envs from the release-candidate tag CI sets in `CROSSPOINT_RC_VERSION`; every other env sets it in `platformio.ini`. Every environment records the display SDK's Git version (`CROSSPOINT_DISPLAY_SDK`). `scripts/git_branch.py` gives those two defines only to the source files that name them, so a branch switch or an SDK bump recompiles about a dozen objects instead of the whole tree. Read them from a `.cpp`, never from a header: a source that includes the header without naming the macro does not get the define. `SystemStatus::firmwareVersion()` and `displaySdkVersion()` in `src/SystemStatus.cpp` show the pattern. During `pio check` and IDE IntelliSense, which compile nothing, the two defines stay global. `CROSSPOINT_GIT_REPOSITORY`, the repository the OTA check asks, is always global.

### Windows: use a short PlatformIO core directory

On Windows, keep PlatformIO's core directory at a short path such as `C:\pio`:

```sh
setx PLATFORMIO_CORE_DIR C:\pio
```

The default (`C:\Users\<name>\.platformio`) makes the build fail with a
`filename or extension is too long` spawn error from the assembler.

Since Arduino-ESP32 3.3.11 the framework contributes ~270 `-I` flags (4.0.0 adds
four more), and GCC forwards all of them to `as`. Measured on the C3 with 3.3.11
and the default path, that command line is **32,771 bytes** against Windows' hard 32,767-character
`CreateProcess` limit -- four bytes over. Every C++ compile dies, and because the
toolchain's `as` is a wrapper that re-spawns the real assembler, it panics
instead of reporting anything useful. A short core directory saves ~18
characters per include path, which is far more than enough headroom.

Linux and macOS are unaffected; their limits are orders of magnitude higher.

## Flash

```sh
pio run --target upload                  # default env
pio run -e x4pro --target upload         # or the env for your board
```

To flash an image that is already built without a rebuild check, use `bin/flash` or `bin\flash.ps1`; see [Testing and Debugging](./testing-debugging.md#flash-and-monitor).

## Host tests

Parsing, layout and cache code is covered by host-side gtest suites in `test/`, built with CMake and run without a device:

```sh
cmake -S test -B build/test
cmake --build build/test
ctest --test-dir build/test --output-on-failure -j
```

Google Test is fetched on the first configure. [Testing and Debugging](./testing-debugging.md) covers running one suite, Windows, and how the suites fit the CI checks.

## First checks before opening a PR

```sh
./bin/clang-format-fix
pio check --fail-on-defect low --fail-on-defect medium --fail-on-defect high
pio run
```

## What to read next

- [Architecture Overview](./architecture.md)
- [Development Workflow](./development-workflow.md)
- [Testing and Debugging](./testing-debugging.md)
