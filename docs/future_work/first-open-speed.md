# First-open speed

The open items are one file each in [first-open-speed/](first-open-speed/). A PR that closes an item deletes its file,
and a follow-up it finds goes into a new file. Neither touches this page or this topic's row in [README.md](README.md).

This page records where a book's first open spends its time, what the work of 2026-12-20 to 2026-12-23 took off, and how
to measure, so the next round starts from the numbers and not from a guess.

## The test case

Every figure below is one book unless it says otherwise: Pride and Prejudice (Project Gutenberg EPUB), opened at chapter
XXIV (spine 7, 55 KB of HTML), cold: the book's cache folder deleted before each open. Reader font Bookerly (TTF), size
12, hyphenation on. A cold open lays out the whole chapter before the reader has its page count. The figures come from the
log lines of the build, chiefly `createSectionFile spine=7 done: total=…ms (… parse=…)`.

## Where the time went (X3, 2026-12-20)

The whole open from entering the reader to the chapter built took about 7 s on master of 2026-12-20, by its log stamps:

| Phase | Time | What it was |
|---|---|---|
| Reader entered to indexing | 667 ms | 58% SPI: every look into the not-yet-made book folder scanned `/.crosspoint` from the root (~100 ms a scan with 299 entries) |
| Indexing | 375 ms | NCX table of contents 237–250 ms (a 117 KB XML file for 63 entries) |
| CSS | 198 ms | |
| Book-font probe | 256 ms | 8 of 17 spine items read, 29 KB |
| To the build's start | 155 ms | |
| Chapter build | 5,270–5,450 ms | including page 1's refresh, during which the build stalled |

## What was done

Each PR was measured against master in its own session, interleaved (master, change, master, change). Where the cache
files were hashed (#1213, #1217, #1221, #1222), the laid-out chapter stayed byte-identical. The baselines differ from
session to session (#1221's master did not have #1217 yet), so the savings do not add up exactly; together they come
to about 2.4 s on the X3.

| PR | Change | Measured |
|---|---|---|
| #1195 | `HeldFolder` remembers the book folder it found missing | X3: reader entered to build start 1.60–1.66 → 1.11–1.15 s (about −500 ms; grows with the number of books) |
| #1196 | `ParsedText::addWord` walks a word once | X3: parse 3,415–3,443 → 3,088–3,111 ms (−9.6%) |
| #1197 | A repeated word is measured once per chapter build (widths in `WordShapeCache`) | X3: parse 3,415–3,443 → 3,266–3,287 ms (−4.3%) |
| #1204 | The button sampler rests at 20 ms between presses | X3: sampler 5.2% → 2.8% of the CPU; open 5.82–5.89 → 5.71–5.73 s (−130 ms) |
| #1212 | The SAX tokenizer takes text, attribute values and names a run at a time | X3: open to `BUILD_DONE` 5,900–6,010 → 5,760–5,800 ms (−150 ms); TOC 236 → 175 ms |
| #1213 | The X3's chapter build runs through page 1's refresh | X3: open to `BUILD_DONE` 5,606–5,759 → 5,035–5,061 ms (−570 ms) |
| SDK #60, #1217 | The X3's build runs through the 200 ms settle and the gray waveform | X3: section build 3,912–3,976 → 3,505–3,527 ms (−430 ms) |
| #1221 | A paragraph is scanned for a script only where its bytes went in (`ScriptBytes`) | X3: section build 3,937–3,961 → 3,780–3,833 ms (−140 ms) |
| #1222 | The word cache reads and compares its 64-bit hash in 32-bit halves | X3 not run. Murphy: section build 3,657–3,681 → 3,568–3,587 ms, but the S3 build had no ROM shift calls to remove and nearly every function moved, so that figure is most likely code placement, not this change |

## Where the chapter build's time goes now

The X3's sampling profile of the chapter build after #1213 (before #1217, #1221 and #1222): the loop task's 3,390
samples, about 1 ms each, grouped by function.

| Share | ~ms | Group | Largest entries |
|---|---|---|---|
| 15.7% | 530 | Line layout | `ParsedText::extractLine` 77, `runLayoutPass` 53, `hyphenateWordAtIndex` 51, `TextBlock::TextBlock` 38, `spaceBefore` 38 |
| 11.9% | 400 | Font metrics, glyph lookup | `TtfFont::StyleProvider::kerning` 46, `EpdFont::findGlyph` 32, `applyLigatures` 31, the font and scale `std::map` finds ~50 |
| 10.3% | 350 | SD over SPI | `SPIClass::transferBytes` 144, `spiWriteNL` 93, single-byte `SPIClass::transfer` 56 (card waits) |
| 9.9% | 340 | HTML parser | `ChapterHtmlSlimParser::startElement` 49, `consumeText` 45, `flushPartWordBuffer` 26 |
| 7.8% | 260 | Memory | `memcpy` 37, `malloc`/`free`, strings |
| 3.9% | 130 | Critical sections | a sample due while interrupts are masked is taken when they come back on, so the time lands on the unmasking function |
| 3.2% | 110 | XML tokenizer | `SaxParser::feed` 44, `yxml_parse` 36 |
| 3.0% | 100 | Hyphenation | `liangBreakIndexes` 61, the pattern automaton 31 |
| 2.6% | 90 | UTF-8 and script scans | most of it removed by #1221 |
| 2.4% | 80 | CSS | |
| 2.3% | 80 | 64-bit divides (ROM) | `__udivdi3` 46, `__divdi3` 29 |
| 1.2% | 40 | Clock reads | `systimer_hal_get_counter_value` 26 |
| 24% | 830 | Everything else | no entry above 31 ms |

No function takes more than about 4% of the build. What is left is spread out: each item in
[first-open-speed/](first-open-speed/) is worth roughly 1–4% of a build. Today's master builds the chapter in about
3.4 s on the X3 (an estimate from the PRs above; not measured) and 3.66 s on the Murphy (measured 2026-12-23).

## How to measure

- **One session, interleaved, cache hashed.** Flash master and the change into app1 in turn, open the chapter cold
  four times each, and hash the cache files (`FS:HASH`) after each round. A change that moves layout shows there.
- **CI builds against CI builds**, or local against local: a local Windows C3 build lays chapters out about 8% slower.
- **Dev builds walk the heap on a reader open** (about 100 ms, `LOG_LEVEL` 2 and up). Release builds do not.
- **Rank by the device profile, never by a host benchmark.** #1212 made the tokenizer 2.7× faster on the host and saved
  2.5% on the X3, because the tokenizer is about 3% of the device's time.
- **A profile share is not a forecast.** #1221's functions took 44 ms in the profile and the change saved 140 ms on
  the X3; why is not known.
- **Code placement moves a build.** Between master and #1222 nearly every flash function of the Murphy build moved by
  44–104 bytes, and its chapter build ran 90 ms faster, although the S3 code had none of the ROM calls #1222 removes.
  Read a small A/B difference with that in mind, and check in the ELF that the mechanism exists on the board measured.
- **The sampling profiler is not in the tree.** It was a test-only patch: a 1 kHz timer interrupt records the
  interrupted program counter per task into a buffer, dumped over the serial test API and symbolised offline against
  `firmware.elf`. It must skip samples while the CPU runs below 80 MHz: `HalPowerManager` drops the clock to 10 MHz in
  waveform waits, the timer keeps its pace, and the interrupt then outlasts its period and hangs the X3. Its
  stack-scanned "inclusive" mode reads stale stack words and gives only broad strokes.

## Looked at and not worth it

- **Another SD library.** SdFat (patched, `USE_SPI_ARRAY_TRANSFER`, `USE_SEPARATE_FAT_CACHE`) is the fastest SPI SD
  stack for these chips; Arduino's `SD` and ESP-IDF's `sdspi` sit on FatFs and are slower. The SDMMC boards already use
  ESP-IDF's native driver under SdFat's file system. The X3/X4 card runs at 40 MHz, the C3's practical limit through
  the GPIO matrix.
- **SdFat's dedicated-SPI mode.** It keeps a multi-sector transfer open across calls. On the X3 and X4 the card shares
  the bus with the panel, so the transfer would have to end whenever the display takes the bus, and a slip corrupts
  the card. Estimated at 50–100 ms a build at best; not measured.
- **Dropping the extracted chapter file.** The X3 inflates the chapter to a file and parses it back, but the file
  (`html_<spine>.bin`) stays in the cache for later re-layouts.
- **A faster CPU clock.** The C3 already runs at its 160 MHz maximum. The rule kept: during heavy work the clock stays
  high, and only idle time may clock it down.
