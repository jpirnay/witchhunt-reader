# Most of the Murphy's build does not scale with the CPU clock

Part of [First-open speed](../first-open-speed.md).

**What is open.** On the Murphy (ESP32-S3), a cold build of P&P spine 8 ("Time to parse and build pages") took 3.50 s at
240 MHz, 3.91 s at 160 MHz and 5.23 s at 80 MHz (measured 2026-12-23 with a dev-only clock command, master 8f0f1ec53).
Fitted as a fixed part plus CPU work divided by the clock, about 0.87 s of the 3.50 s is CPU work and about 2.6 s does
not scale with the clock; the fit predicts 3.94 s at 160 MHz against 3.91 s measured.

**Why it matters.** CPU-side changes can at most take from the quarter that scales. The rest is time spent waiting on
memory and I/O that run on their own clocks:

- code fetched from external flash through the instruction cache (a cache miss costs the same at any CPU clock);
- data in PSRAM: the S3 boards lend a 256 KB build arena from PSRAM, and the word cache lives in its free tail;
- the SD card (SDMMC on the Murphy).

Which of the three dominates is not known. Code placement already showed up: between master and #1222 almost every
flash function moved 44–104 bytes and the build ran 90 ms faster, although the S3 code had none of the calls #1222
removed.

**Where.** The build arena (`BuildArena`, 256 KB of PSRAM on the S3 boards; the Murphy's log reports `arena: cap=262144`),
the section build in `lib/Epub/Epub/Section.cpp`, and where the S3 links the layout and parser code.

**What was tried.** Nothing yet.

**Estimate.** Unknown, but the ceiling is large: about 2.6 s of 3.5 s. Not measured on the C3s, which have no PSRAM and
run code from flash through a smaller cache.

**Next step.** Split the fixed part: A/B the build with the arena in internal RAM where it fits, and try the S3's
performance counters (ESP-IDF `perfmon`; whether they count cache misses on the S3 is not checked). Run the same clock
sweep on the X3 (80 and 160 MHz) to see how much of the C3's build waits.
