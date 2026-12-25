# The phases before the chapter build are not re-measured

Part of [First-open speed](../first-open-speed.md).

**What is open.** The steps of a first open before the chapter build were last measured on the X3 on 2026-12-21: the
table of contents and the probe in #1212's A/B, CSS and OPF in a profile taken before #1195 merged.

| Phase | Last figure |
|---|---|
| NCX table of contents | 175 ms after #1212 (P&P's `toc.ncx`: 117 KB for 63 entries) |
| Book-font probe | ~200 ms after #1212 (8 of 17 spine items, 29 KB) |
| CSS | ~140 ms for 3.8 KB |
| OPF | 84 ms |

No whole open, from entering the reader to the chapter built, has been measured on master since #1213, #1217, #1221.

**Why it matters.** Together these phases are about 0.6 s, paid once per book. The NCX phase reads 117 KB to keep 63
entries; the probe reads half the book's spine items.

**Where.** The table of contents and OPF parsers (`lib/Epub/Epub/parsers/`), `BookFonts` (the probe), the CSS parser
and its cache.

**What was tried.** #1212 made the tokenizer take text a run at a time (TOC 236 → 175 ms).

**Estimate.** Unknown: no cause beyond the bytes read has been found.

**Next step.** Measure a whole cold open on today's master on the X3, phase by phase from the log stamps, before
choosing anything here.
