# Link-time optimisation — design

> **Status.** On for every env: `custom_lto = yes` in `[base]` of `platformio.ini`, with `custom_lto_exclude =
> NimBLE-Arduino OtShaper`. Scripts: `scripts/lto.py` (the compile side, a `pre:` script), `scripts/lto_link.py` (the
> link side, a `post:` script). Made LTO-aware: `scripts/check_no_float.py` (reads machine code with objdump),
> `scripts/check_tinyusb.py` (reads renamed symbols), `scripts/git_branch.py` (applies the per-source flags to the
> objects it builds). Host tests: `test/lto/`, `test/tinyusb/`. Measured on the X4 and X3 (C3) and the Murphy, X4 Pro,
> T5S3 and Picco (S3) on 2026-12-07, master c112d7e68.

## What it is

Without LTO, GCC compiles each source file to machine code on its own, and the linker only places what it gets.
A function that another file calls cannot be inlined there, a constant argument that every caller passes cannot be
folded into the callee, and code that only one file's call keeps alive stays in the image.

With `-flto`, each object holds GCC's intermediate code (GIMPLE bytecode) instead. At the link, the linker hands the
bytecode objects to GCC's LTO plugin, which sees the whole program at once: it inlines across files, specialises
functions for the constants their callers pass (`.constprop` clones), merges identical functions and drops the ones
nothing reaches. Then it compiles the result to machine code in partitions (`-flto=auto`: one job per CPU) and gives
the objects back to the linker.

What it covers here: everything PlatformIO compiles, which is the app, its libraries, the SDK's libraries and the
Arduino core's sources. The framework's prebuilt ESP-IDF archives (Wi-Fi, lwIP, FreeRTOS, newlib, the Bluetooth
controller, and on the C3 the rebuilt core of `docs/design/c3-core-rebuild.md`) are not recompiled, so they stay plain
objects. LTO links them as before.

## How it is built

`scripts/lto.py` appends `-flto=auto -fconserve-stack` to the env's `CCFLAGS`, and registers a build middleware that
changes the flags of two kinds of source:

- **A source in an excluded library** compiles with `-fno-lto` and without `-fconserve-stack`, as it would with LTO
  off. A library is named by its folder: `custom_lto_exclude` lists folder names, matched against the source's path
  components (a folder `OtShaperTools` is not `OtShaper`). The two in the list are traps 2 and 3 below.
- **A float-free source** (one listed in `FLOAT_FREE` of `scripts/check_no_float.py`; `lto.py` imports the list) gets
  `-ffat-lto-objects` as well: its object then holds machine code next to the bytecode, which is what the float check
  reads (trap 4).

`scripts/lto_link.py` rewrites `LINKFLAGS`: it drops the framework's `-fno-lto` (trap 1), adds `-flto=auto` and
repeats the compile's code-generation flags: every `-O`, `-f`, `-m` and `-g` flag of `CCFLAGS` but the LTO switches and
the diagnostics options. The link-time compile is the one that writes the firmware's code, so it needs `-Os`,
`-ffunction-sections`, `-fno-jump-tables`, the target's `-m` flags and `-g` (trap 5) just as the compile did.

Both scripts stand aside in pioarduino's hybrid compile of the C3 core: that run compiles the ESP-IDF itself and links
nothing of ours. `lto_link.py` sees it by `ARDUINO_LIB_COMPILE_FLAG == "Build"`, which pioarduino sets too late for a
`pre:` script; `lto.py` asks `scripts/patch_pioarduino_cache.py`, which decides it (`CP_REBUILDS_CORE`). With LTO left
on there, every cold C3 build fails at that run's link with "plugin needed to handle lto object".

To turn it off for one env, give that env `custom_lto = no`: a size investigation that reads `firmware.map` needs that
(trap 10). To keep one more library out, add its folder name to `custom_lto_exclude` in `[base]`.

## Measured

Builds on 2026-12-07, master c112d7e68 against this change in the same worktree, PlatformIO core 6.1.19 (the C3 envs in
`~/.platformio`, the S3 envs in a second core directory whose ESP32-S3 package still had its Bluetooth include paths).
`Total image size` from the build's own size report; static RAM from the `RAM:` line.

| env | image, master | image, LTO | delta | static RAM delta |
|---|---|---|---|---|
| `default` (X4, X3) | 6,472,445 | 6,156,289 | −316,156 | −480 |
| `gh_release` | 6,334,093 | 6,017,247 | −316,846 | −456 |
| `murphy` | 6,301,613 | 6,035,161 | −266,452 | −208 |
| `x4pro` | 6,239,549 | 5,974,521 | −265,028 | −176 |
| `lilygo_t5s3` | 6,233,395 | 5,965,547 | −267,848 | −192 |
| `picco` | 6,246,877 | 5,982,513 | −264,364 | −192 |
| `x4c` | 6,186,798 | 5,927,562 | −259,236 | −216 |
| `sticky` | 6,172,530 | 5,911,570 | −260,960 | −128 |
| `eego_a4` | 6,228,437 | 5,964,005 | −264,432 | −192 |

The same env with `custom_lto = no` came out at master's 6,472,445 B. Without `-fconserve-stack` (trap 9) the C3 saved
15 KB more (`default` −331,408) and the S3 envs about 14 KB less (`murphy` −252,340): on the C3 holding inlining back
costs code, on the S3 it saves some.

Where it comes from (`size -A`):

| section | `default` master | `default` LTO | `murphy` master | `murphy` LTO |
|---|---|---|---|---|
| `.flash.text` | 3,530,156 | 3,231,108 (−299,048) | 3,202,496 | 2,954,688 (−247,808) |
| `.flash.rodata` | 2,839,936 | 2,823,472 (−16,464) | 2,947,512 | 2,930,156 (−17,356) |
| `.iram0.text` | 68,960 + 160 | 68,964 + 156 (0) | 114,515 | 113,371 (−1,144) |
| `.dram0.data` | 19,505 | 19,073 (−432) | 30,938 | 30,794 (−144) |
| `.dram0.bss` | 47,568 | 47,520 (−48) | 61,736 | 61,672 (−64) |
| `.flash.init_array` | 488 | 292 (−196) | | |

On the C3 the app's code and read-only data share the 128 pages of the flash MMU with every `esp_partition_mmap`,
the font cache's above all (`docs/design/flash-area.md`). Counted from `_instruction_reserved_end` and
`_rodata_reserved_end`, `default` takes 50 code pages and 44 rodata pages instead of 54 and 44: four pages more for
the font cache, and 45,660 B left in the last code page.

Build time, on a 32-thread desktop: a `pio run -e default` whose objects are all built (the ELF deleted) took 29.0 s
with LTO and 27.9 s with `custom_lto = no`; PlatformIO's start-up and the post-link checks are in both. A CI runner has
fewer cores for the link-time compile's partitions.

## Device runs

Each board ran a master build and the LTO build with `-DENABLE_BOOT_HEAP_DIAGNOSTICS` from the same worktree, in the app
slot the board was not running (the Picco, on Onyx's table with one app slot, as `picco_stock` in its only slot, its own
firmware saved first and written back after), through the same `tools/devctl.py` script: Home, the test book's cache
removed, the book opened at its start (`ACT:READER`; X4 and X3: `/test/The Anarchy - Dalrymple, William.epub`, Murphy:
`/test/people.epub`, X4 Pro: `/test/People We Meet on Vacation - Emily Henry.epub`, T5S3: `/test/Kings Avatar _ Quanzhi
Gaoshou, The - Butterfly Blue.epub`, 1,732 spine items, Picco: `/test/moby-dick.epub`), 14 page turns each waited out to
the screen (`IDLE:SCREEN`), the look-ahead builds waited out, 4 more turns, Home, the Bluetooth radio on and off
(`BLE:ON`, `BLE:OFF`), and on the C3 boards a standing lend of the secondary framebuffer taken back (`LEND:STANDING`,
`LEND:RECLAIM`). The X3, the T5S3 and the Picco then opened a book with pictures from its start (cache removed) and
turned 12 pages: `/test/alice-illustrated.epub`, `/test/Strange Pictures - Uketsu, Jim.epub` and `/test/imgbench.epub`
(a chapter each for PNG and JPEG pictures up to 1601 x 1201). Stack high-water marks are the diagnostics build's
`loopTask stack high-water` and `Render pass done ... stack high-water` lines, the lowest of the run.

"LTO, plain" is LTO without `-fconserve-stack`, the build that showed trap 9. Times in ms from `IDLE`; heap is
free / largest block at Home after the boot, on the X3 at Home after the book (the LTO build's first boot resumed the
book the owner's firmware had open, so its boot figures are not comparable); stack figures are bytes left free at the
deepest point.

| board, build | book open | 14 turns, sum / median | heap at Home | loop task | render task |
|---|---|---|---|---|---|
| X4, master | 3,131 | 22,885 / 1,621 | 83,896 / 65,524 | 9,432 | 2,284 |
| X4, LTO plain | 2,647 | 23,322 / 1,609 | 84,340 / 65,524 | 7,144 | 2,220 |
| X4, LTO | 3,314 | 21,786 / 1,617 | 84,380 / 65,524 | 9,192 | 2,220 |
| X3, master | 1,649 | 18,200 / 1,086 | 72,576 / 47,092 | 9,420 | 3,984 |
| X3, LTO | 2,563 | 17,747 / 1,078 | 73,016 / 57,332 | 9,108 | 3,876 |
| Murphy, master | 2,168 | 12,994 / 930 | 183,604 internal | 9,292 | 4,920 |
| Murphy, LTO plain | 2,547 | 13,104 / 938 | 185,120 internal | 6,388 | 4,344 |
| Murphy, LTO | 2,178 | 12,997 / 926 | 185,104 internal | 8,976 | 4,680 |
| X4 Pro, master | 3,505 | 16,730 / 1,169 | 182,780 internal | 9,244 | 5,064 |
| X4 Pro, LTO | 3,470 | 16,447 / 1,170 | 184,004 internal | 8,940 | 4,832 |
| T5S3, master | 5,046 | 28,592 / 1,732 | 128,592 internal | 8,604 | 2,228 |
| T5S3, LTO | 5,261 | 28,810 / 1,770 | 130,124 internal | 8,220 | 2,068 |
| Picco, master | 3,465 | 12,094 / 780 | 178,308 internal | 8,632 | 2,624 |
| Picco, LTO | 3,457 | 12,107 / 784 | 179,508 internal | 8,196 | 2,620 |

The loop task has 16,384 B on every board. With LTO it kept 240 to 436 B less at its deepest point, the render task 4 to
240 B less; the T5S3's render task has the least left, 2,068 B against master's 2,228. Page turns and the look-ahead
builds take the same time within the run-to-run spread. The first page is one sample each and swings by a second between
runs of the same build, so its column says little. The X3's look-ahead builds took 7,249 ms on master and 6,683 ms with
LTO; its picture book opened in 2,637 and 2,578 ms and turned 12 pages in 17,356 and 17,150 ms. The T5S3's picture book
opened in 5,500 and 5,478 ms and turned 12 pages in 90,501 and 86,931 ms (1.7 to 25.3 s a turn), the Picco's in 2,563
and 2,612 ms and 35,150 and 35,096 ms. The T5S3's wait for the look-ahead was 3,176 ms on master and 5,271 ms with LTO:
in the LTO run two background builds were preempted by page turns and set aside until a page stayed up, so they ran
after the turns instead of between them; the same chapters built in 511, 800 and 691 ms on master and 529, 826 and 715
ms with LTO. Summed over the chapters both runs of a board built, the parse time with LTO went from 19 % less (X3) to
2.6 % more (T5S3), with no direction. In every run, master and LTO alike: the C3 boards' Bluetooth pool held 34,216 B
with the radio up and 0 after `BLE:OFF`, with no spill to the heap; the S3 boards started and stopped the radio with no
refusal; the lend came back with `corrupt=0`; no heap-integrity error, abort or panic in the log.

The X4 also ran the update check on the LTO build (Settings, System-Update, check for updates): Wi-Fi joined, the TLS
request to the release server completed with certificate validation on (`skipHttpsValidation` 0), and it offered the
one language-pack update there was; cancelled. Its loop task's low-water mark did not move during the check: the
section build stays the deeper path.

## The traps

1. **The framework links with `-fno-lto`.** pioarduino's builder puts `-fno-lto` in `LINKFLAGS`. GCC's driver passes
   the LTO plugin to the linker only when `-fno-lto` is nowhere on the command line, whatever comes after it, and
   without the plugin every bytecode object fails to link: `plugin needed to handle lto object`. `lto_link.py` drops
   the flag, and so must run as a `post:` script: the builder writes `LINKFLAGS` after the `pre:` scripts ran.

2. **`--wrap` does not hold for a function defined in bytecode.** `-Wl,--wrap=f` sends every undefined reference to
   `f` to `__wrap_f`, and `__real_f` to `f`. The linker does rename the references in bytecode objects too
   (`-Wl,--trace-symbol` lists `ble_gatts.c.o (symbol from plugin): reference to __wrap_nimble_platform_mem_free`), but
   when `f` and the wrapper are both bytecode, the link-time compile sees both bodies and inlines across them, and some
   calls reach `f` without the wrapper. Measured on the X4 with NimBLE-Arduino under LTO: after `BLE:OFF` the Bluetooth
   pool (`lib/hal/HalBlePool.h`) still counted 12,680 B as in use, the heap had grown by 12 KB (pool blocks, which
   live in the secondary framebuffer, freed into the heap), and the next `BLE:ON` was refused (`BufferBusy`). With
   NimBLE kept out, every run gave the pool back to 0. So a library whose own functions are wrapped stays out of LTO.
   A wrapped function that a prebuilt archive or the ROM defines is safe: the call has to go through the symbol, and
   the rename holds (`panic_*`, `printf`, `bootloader_common_check_efuse_blk_validity`; on the S3 also the framework's
   `longjmp`, which FreeType's `ftgrays.c` calls from bytecode, and `log_printf`, see below). Our `__wrap_` functions
   themselves may be bytecode.

   How to check: on RISC-V, count the references to each `__wrap_` symbol in a full disassembly written to a file,
   master against LTO. On `default` they are identical for all twelve wraps (`nimble_platform_mem_malloc` 4, `_calloc`
   6, `_free` 12, `btdm_osi_funcs_register` 1, `panic_abort` 2, the other three panic functions and the efuse check 1
   each, `printf` 4, `fprintf` 1). Count every form: under LTO the library moves further from the wrapper and its calls
   become `auipc` + `jalr` instead of `jal`, so a pattern for `jal` alone counts zero (the first probe took that for a
   bypass; the device run above is the proof). On Xtensa a disassembly cannot be counted: calls load their target
   from a literal (`l32r a8, ... (<__wrap_log_printf>)`), and objdump leaves a large part of an LTO image undecoded
   (618,445 lines of `murphy`, against 229,952 on master). There, link once with `-Wl,--trace-symbol=f` and
   `-Wl,--trace-symbol=__wrap_f` and read which objects and partitions (`/tmp/cc*.ltransN.ltrans.o`) reference which.
   The S3 framework wraps `log_printf`, which the Arduino core defines in bytecode (`esp32-hal-uart.c`), for
   ESP Insights' log hook (`esp_diagnostics`); 15 partitions reference `__wrap_log_printf` and none `log_printf`. A
   call inside the partition that holds `log_printf` would not show there; at worst a log line misses a hook this
   firmware does not use.

3. **LTO inlines flash code into `IRAM_ATTR` functions.** An `IRAM_ATTR` function is placed in IRAM, and so is
   everything inlined into it. OtShaper's hot path is `IRAM_ATTR` on the C3; under LTO it took in helpers from other
   files and `.iram0.text` grew by 6,358 B, which the C3 takes from the heap. Excluded, `.iram0.text` is master's
   to the byte. After any change to the exclusions or to `IRAM_ATTR` code, compare `.iram0.text` with master.

4. **A bytecode object's symbol table lists what the file could use, not what it uses.** `check_no_float.py` read
   undefined symbols with `nm`, which loads the LTO plugin and reads the bytecode's table: it reported `lroundf` in two
   files whose machine code calls no such thing. The check now reads the machine code's table with `objdump -t`,
   which `-ffat-lto-objects` puts in the float-free sources' objects, and fails the build on an object that holds
   bytecode only (it carries the `__gnu_lto_slim` symbol), rather than pass it unread. Over 925 objects of a plain
   build, `nm -u` and `objdump -t` gave the same undefined symbols.

5. **Line information needs `-g` at the link.** The machine code comes out of the link-time compile; without `-g` there,
   no LTO-compiled function had a line table and every backtrace address decoded as `??:?`. With the compile's flags
   repeated: of 485 return addresses sampled from call sites in the LTO image, 53 had no line, against 52 of 524 on
   master: the prebuilt archives, which carry no line tables either way. A function's very first instruction may map
   to no line under LTO (`ReaderActivity::onEnter`); return addresses, which is what a backtrace holds, do.

6. **`git_branch.py` builds some objects itself.** Its middleware compiles the sources that use the version defines
   with those defines and returns the object, so a later middleware sees an object node, not a source: `lto.py` must
   be listed after it and leaves such nodes alone. For those sources `git_branch.py` applies `lto.py`'s per-source
   flags itself, through the env's `CP_SOURCE_CCFLAGS`: `src/main.cpp` is one of them, and it is float-free.

7. **Symbols are inlined away or renamed.** A function inlined into all its callers leaves no symbol, and a static
   promoted across partitions is renamed: `name.lto_priv.0` on RISC-V, `name$lto_priv$0` on Xtensa. The TinyUSB link
   check required `tud_msc_set_sense`, which LTO inlined: every S3 env with USB storage failed after the link. It now
   requires `mscd_init`, which the class driver table takes the address of, and compares names without the suffix, so
   a forbidden static cannot pass renamed. Any check that names symbols needs the same care.

8. **Weak definitions.** Two weak `getArduinoLoopTaskStackSize()` exist: the Arduino core's default
   (`cores/esp32/main.cpp`) and the SDK's 16 KB (`freeink-sdk/libs/ui/FreeInkUI/src/FreeInkUI.cpp`). Which one wins
   is up to the linker either way; under LTO the call is inlined, and `app_main` loads `lui a2,0x4` (16,384) right
   before `xTaskCreatePinnedToCore`: the SDK's still wins.

9. **Inlining across files grows stack frames.** When a callee is inlined, its locals move into the caller's frame;
   two inlined callees that run one after the other may not share their slots. On the section build's chain, in
   `default` without `-fconserve-stack`, `Section::startBuild`'s frame grew from 240 to 1,040 B, `Epub::load`'s from
   416 to 1,280 B and `Section::stepSectionBuild`'s from 224 to 864 B (the last two as `.constprop` clones). In the
   device run the loop task's deepest point, during the first section builds, went 2,288 B deeper on the X4 and
   2,904 B on the Murphy. `-fconserve-stack` makes GCC's inliner refuse an inline that grows a large frame too much
   (it sets `large-stack-frame` to 100 and `large-stack-frame-growth` to 400). With it the loop task comes within
   240 to 436 B of master's on the six boards run, the render task within 4 to 240 B, for 15 KB of flash on the
   C3 (on the S3 it saves 14 KB). These are the paths the script ran, not a bound: a deeper chapter, a TLS
   handshake on another screen or a bigger picture can go deeper, on master too.

10. **The map file no longer attributes code to objects.** Code that went through the link-time compile is listed
    under the partitions' temporary objects (`/tmp/cc*.ltrans0.ltrans.o`), not under its library's `.o`. Per-library
    size work from `firmware.map` needs a build with `custom_lto = no`. `scripts/float_inventory.py` reads the ELF's
    line tables instead, and still works; a float call it lists may sit in code inlined from another file.

11. **Static constructors are merged.** The 122 entries of `.init_array` became 73: LTO merges the constructors of a
    partition into one function. C++ leaves the order across files unspecified, but a link order that used to work
    can change with it. Both boards booted and ran every screen of the script; no constructor here is known to read
    another file's global.

## What was not run

- The experimental boards (X4 Classic, Sticky, EEGO A4): built, not run; no unit is here. The Picco ran
  `picco_stock`; `picco`, on our own partition table, was built, not run.
- Sleep and wake, a linked Bluetooth remote, KOReader Sync, OPDS, the web server and File Transfer, a full chapter
  with pictures on the render task.
- A release build (`gh_release`) on a device; the device runs used the dev env with the diagnostics define.
