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

**What it probably is (not proven by a counter-test).** The time grows in step with the files in the book's work folder.
Each picture leaves three there: the extracted `.png` and two pixel caches (`.1bit.pxc`, `.bayer.pxc`). FAT finds a name
by reading the folder from its start, and one picture asks for several names, some of them not there yet. The place of a
picture in the archive does not explain it: the same eight pictures (`p035` to `p042`) took 0.25 s each on the X3 in the
new folder and 0.57 s in the run before, whose folder already held pictures of later pages.

**Why it matters.** The reader seems not to react to a page turn. A book that sets rare characters or formulas as small
pictures could be hit; none was tried.

**Where.** `EpubReaderActivity::renderContents()` calls `warmImagesClimbingLadder(..., drawsPage=true)`, which turns
`stopForInput` off for `Page::warmImageCaches()`. For each picture, `ImageBlock::render()` looks for the pixel cache,
`decodePngInPlace()` opens the archive to ask whether the entry is stored, and `ImageBlock::ensureExtracted()` writes
the `.png` under a `.part` name and renames it (`Epub::extractItemToFileOnce()`). The log shows the end of the archive
looked up three times for each picture. `HeldFolder` (`lib/hal/HalStorage.cpp`) saves finding the work folder itself, not
the search inside it.

**Next step.** First the counter-test: the same pages twice, once with the pictures of the other pages in the work folder
and once with the folder emptied before. If the folder is the cause, there are two ways: fewer files for a picture (a
small deflated PNG could be inflated in memory and never written), or subfolders, as the laid-out chapters have them
(`Epub::spineCacheDir`). Either changes where a book's pictures are looked for, so old work folders need a thought. Apart
from that, a page could show its text at once with boxes for the pictures, as it already does beside a running layout
(`imagesWaitForBuild`).

Related: [A large PNG keeps a key or a tap waiting](a-large-png-keeps-a-key-waiting.md).
