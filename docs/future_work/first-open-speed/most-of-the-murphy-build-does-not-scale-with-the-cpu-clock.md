# Most of the Murphy's build does not scale with the CPU clock

Part of [First-open speed](../first-open-speed.md).

**What is open.** On the Murphy (ESP32-S3), a cold build of P&P spine 8 ("Time to parse and build pages") took 3.50 s at
240 MHz, 3.91 s at 160 MHz and 5.23 s at 80 MHz (measured 2026-12-23 with a dev-only clock command, master 8f0f1ec53, DIO
flash). Fitted as a fixed part plus CPU work divided by the clock, about 0.87 s of the 3.50 s is CPU work and about 2.6 s
does not scale with the clock; the fit predicts 3.94 s at 160 MHz against 3.91 s measured. Reading the flash over four
data lines has since taken about 1 s off a build of similar length (below). Waiting on the flash does not scale with the
CPU clock, so that second most likely came out of the fixed part, but no sweep has been run on QIO yet.

**Why it matters.** CPU-side changes can at most take from the part that scales. The rest is time spent waiting on
memory and I/O that run on their own clocks: code fetched from external flash through the instruction cache, data in
PSRAM, and the SD card (SDMMC on the Murphy). Code placement shows up too: between master and #1222 almost every flash
function moved 44–104 bytes and the build ran 90 ms faster, although the S3 code had none of the calls #1222 removed.

**Where.** The section build in `lib/Epub/Epub/Section.cpp`; the arena the display lends it in place of its secondary
buffer (`PSRAM_ARENA_BYTES`, 256 KB of PSRAM, `lib/hal/HalDisplay.cpp`); the board's flash mode in `platformio.ini`.

**What was tried.** Both on one Murphy, 2026-12-24, on P&P spine 8 with Bitter 9 pt (136 pages; the sweep above had 103,
so its times do not compare):

- **Quad flash (QIO).** #1231 put the Murphy on QIO: a QIO bootloader switches the flash to four data lines. On the same
  code, 18 cold builds each, "Time to parse and build pages" went from 3,470 to 2,430 ms and the section build from about
  3,800 to 2,730 ms (−28%). An update over the air or from the card keeps the old bootloader and gains nothing (#1231).
- **The build arena in internal RAM: no gain.** A test-only build swapped the lent arena for a 96 KB block in internal
  RAM, a 96 KB block in PSRAM, or the usual 256 KB of PSRAM, six cold builds each, interleaved in one boot. The three were
  within about 20 ms of each other on DIO and on QIO, with the same output and the same word-cache hits. Raw speed, from a
  test-only bench at 240 MHz: up to 32 KB, the data cache's size, PSRAM is as fast as internal RAM; over 64–96 KB it reads
  2× slower, reads at random 6× slower (271 against 46 ns) and writes and copies 17–22× slower. The flash mode does not
  change these figures. So the build's working set in the arena stays inside the cache. Internal RAM could not hold the
  256 KB arena anyway: its largest free block is about 120–139 KB, and a 96 KB block took its low point to about 45 KB.

- **A 32 KB instruction cache.** Counted on a Murphy on 2026-12-31 (QIO, another chapter): with the core's 16 KB a build
  of 8.22 s had 4.72 M instruction cache misses, at about 1.1 us each. With 32 KB it had 2.39 M and took 5.73 s. So most
  of what does not scale was the wait for code, and about 2.6 s of it is left
  (`docs/contributing/board-support.md`, "Instruction cache").

**Estimate.** At most the 2.6 s of 5.73 s that misses still cost there; no change that would take it is known.

**Next step.** Repeat the clock sweep with the 32 KB cache to size what still does not scale; besides code fetch, the SD
reads are the remaining suspect. The cache counts its own misses (`EXTMEM_IBUS_ACS_MISS_CNT_REG`), always on. Run the same clock sweep on the X3 (80 and 160 MHz). QIO on the S3 boards that still run DIO (X4 Pro, X4
Classic, Picco, EEGO A4, and the experimental Sticky) is untried (`docs/contributing/board-support.md`, "PSRAM").
