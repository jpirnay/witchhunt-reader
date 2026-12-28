# Finding a picture's file can get four times slower on the X3

Part of [First-open speed](../first-open-speed.md). Planned for: 2.61, first of all to see whether it still happens.

**Open, cause not known.** The image lane decodes the pictures of a page into the book's folder on the card. In a master
build of 2026-12-26 (`c5010b5a8`, before #1381) each lookup of a file by name there became three to four times slower at
some moment between two pictures of one page, and stayed so until the book was opened again.

**Measured** on an X3 in a test book with 100 small PNGs a chapter, from the log line "Failed to open file for reading:
...1bit.pxc" to "Not stored in the archive, extracting first". That is the lookup and the archive's directory; the
directory's part is 4 to 8 ms.

| Build and run | Lookups | Before | After |
|---|---|---|---|
| `c5010b5a8`, first open | 47 | 13 to 20 ms | 58 to 104 ms, about 7 s after opening |
| `c5010b5a8`, 2,900 sizes known, first chapter | 30 | 31 to 52 ms | 148 to 165 ms, 13 to 15 s after opening |
| the same, next chapter, book opened anew | 6 | 45 ms | 193 to 204 ms |
| the same, the chapter after that | 8 | 51 ms | 76 to 79 ms |
| #1381's build, both runs | 68 | 37 to 54 ms | did not come |

**Why it matters.** A page of 7 or 8 pictures took 3.2 s before and 34.6 s after. #1381's build made each run only
once, which does not show that the slow phase is gone. No later build was looked at for it.

**Ruled out.**
- The length of the folder: the first lookup after opening the book again was fast, with more files in it.
- The decoding: 25 to 52 ms a picture in both phases. The lane holds the full CPU clock all the time.
- Little memory: it came with 58 KB free and with 25 KB free.

A lost `HeldFolder` (`HalStorage.cpp`) alone does not explain it, by reasoning: that adds a fixed time to each lookup,
but the time also grew faster from picture to picture (about 1.9 ms instead of 0.3 ms). Not examined: the bus shared
with the panel, the card itself, SdFat's sector cache.

**Where.** `EpubReaderActivity::warmPageForImageLane()`, `decodePngInPlace()` (`ImageBlock.cpp`), the lookups in
`HalStorage.cpp`.

**Next step.** The same first open on today's master, 60 s, with the log on. If the slow phase does not come in three
runs, delete this file. If it comes, log what the lookup reads from the card (sectors, and whether `HeldFolder`
answered) on both sides of the change.
