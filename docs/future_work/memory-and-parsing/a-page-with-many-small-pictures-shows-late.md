# A page with many small pictures shows late

Part of [Memory and parsing](../memory-and-parsing.md). Planned for: 2.61, one of the first.

**Open (R414).** A page shows nothing until all of its own pictures are prepared, and preparing one gets slower with
every picture the book has prepared before. A key stops the preparation of the next pages (#1468), not that of the page
it asked for.

Seen on 2026-12-29 with `505005af4`, in chapter 8 of the test book `look260.epub`: 240 PNGs of 60x40, 170 to
300 bytes each, deflated in the archive, about 18 on a page.

- X3, two presses of a key: 4.5 s of preparation each before the page appeared. In a run before, 14.0 s for one page.
- EEGO A4: preparing pages 2 to 9 took 4.0, 5.8, 7.6, 9.4, 11.3, 12.8, 14.9 and 16.5 s, about 1.8 s more for each page.

The time of one picture, from the logs of those runs:

| Pictures prepared before it, in a new work folder | A4 | X3 |
|---|---|---|
| 1 to 8 | 0.14 s | 0.13 s |
| about 40 | 0.29 s | 0.25 s |
| about 185 | 1.0 s | not run |

The decode is 25 to 28 ms of it at every size of the folder. An ordinary page with one picture took 1.7 s on the X3,
0.14 s of it the picture.

**What it probably is (not proven by a counter-test).** The time grows in step with the names in the book's work folder.
Each picture leaves three files there: the extracted `.png` and two pixel caches (`.1bit.pxc`, `.bayer.pxc`). SdFat finds
a name by reading the folder from its start, and for a name that is not there it reads on to the first slot that was never
used. Deleted names count too, because their slots stay (`FatFile::open()`). On the A4, in ms for one picture:

| Pictures | Look for the cache, open the EPUB | Open the EPUB again | Extract to `.png` | Open it, decode, write cache 1 | Until the next picture | Sum |
|---|---|---|---|---|---|---|
| 1 to 40 | 14 | 13 | 67 | 65 | 35 | 203 |
| 81 to 120 | 38 | 39 | 200 | 173 | 129 | 593 |
| 161 to 200 | 62 | 62 | 347 | 297 | 231 | 1016 |

The sum includes the look-up in the archive (4 to 12 ms) and the second cache file (6 or 7 ms).

The slow run on the X3 fits this. It took 0.56 s for a picture from the first one on, against 0.12 s. Its pictures had been
cleared just before with `ACT:READER:FIRST`, which keeps the reading state: `BookCache::clear()` then deletes file by file
and leaves the folder, with the slots of all names it once held. The fast run had a new folder. If that is the cause,
clearing a book's cache does not make its pictures faster either as long as the folder stays (not tried).

**Why it matters.** The reader seems not to react to a page turn. A book that sets rare characters or formulas as small
pictures could be hit; none was tried.

**Where.** `EpubReaderActivity::renderContents()` calls `warmImagesClimbingLadder(..., drawsPage=true)`, which turns
`stopForInput` off for `Page::warmImageCaches()`. For each picture, `ImageBlock::render()` looks for the pixel cache,
`decodePngInPlace()` opens the archive to ask whether the entry is stored, and `ImageBlock::ensureExtracted()` writes
the `.png` under a `.part` name and renames it (`Epub::extractItemToFileOnce()`). The log shows the end of the archive
looked up three times for each picture. `HeldFolder` (`lib/hal/HalStorage.cpp`) saves finding the work folder itself, not
the search inside it.

**Next step.** First the counter-test: the same pages three times, with the pictures of the other pages in the work
folder, with the folder emptied but kept (`ACT:READER:FIRST`), and with the folder deleted. If the folder is the cause,
there are two ways: fewer files for a picture (a small deflated PNG could be inflated in memory and never written), or
subfolders, as the laid-out chapters have them (`Epub::spineCacheDir`). Either changes where a book's pictures are
looked for, so old work folders need a thought. Apart from that, a page could show its text at once with boxes for the
pictures, as it already does beside a running layout (`imagesWaitForBuild`).

Related: [A large PNG keeps a key or a tap waiting](a-large-png-keeps-a-key-waiting.md).
