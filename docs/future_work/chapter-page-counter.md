# The chapter page counter

Status: open, planned for 2.61. Reported in #1463 (X4, 2.58). Found by reading the code at `6ce1bb41d`; cases A, C
and D seen on an X3 with made-up books (2026-12-28, `23c066aa0`). Case C fits the report best. Case D would need a
second entry for the first file of the chapter itself. The reporter's contents list, asked for in the issue, will tell.

## What one sees

A book can split one chapter over several files. The status bar's page counter then starts again at 1 in the middle of
the chapter: in #1463 the page after 49/49 is 1/49, under the same chapter title. The chapter progress bar and the
page number in the reader's bars take their numbers from the same place (`chapterPageDisplay()`). The text, the
reading place, the book percentage and the jump to the next chapter are right.

Since #325 the reader adds up the files of a chapter (`ChapterPageSpan`, `SpinePageIndex`). For some books it does
not, and counts each file by itself as before.

## Cause

`EpubReaderActivity::resolveChapterBounds()` (`src/activities/reader/EpubReaderActivity.cpp:9094`) looks for the files
that make up the chapter. It gives up, and the counter stays per file, in these cases, asked in this order:

| Case | Where | Condition |
|---|---|---|
| A. Few entries | `EpubReaderActivity.cpp:9100` | The contents name fewer than a quarter of the book's files (`Epub::hasReliableToc()`, worked out in `lib/Epub/Epub/BookMetadataCache.cpp:642`), or the file stands before the first entry |
| B. Out of order | `EpubReaderActivity.cpp:9106` | The entry's file is not in the book, or stands behind the one on screen |
| C. Anchor | `EpubReaderActivity.cpp:9106` | The entry leads to a place in the file (`chapter3.xhtml#start`), even when that place is the top of the file |
| D. Shared file | `EpubReaderActivity.cpp:9109`, `:9110` | The chapter's first file has more than one entry, such as "Part One" and "Chapter 1" |
| E. Very long chapter | `EpubReaderActivity.cpp:9119`, `:9121` | More than 256 files (`MAX_CHAPTER_SPAN_FILES`). Meant so: such an entry is a part, not a chapter |

The level of an entry in the contents plays no role. The conditions are those of 2.58, except that `b3d2afc93` made
case D the same for the first file and the ones after it.

How often it happens: of 80 books looked at, 66 have a chapter of several files. Case C is in 7 of them, case D in 1,
case A in 29 (21 of these have a single entry for the whole book, where a count per file is the better one). Counted
with a script from the contents lists, not with the reader's own parser.

## Seen on an X3

Five made-up books with the same text: 13 files, three chapters of four files each. Only the contents list differs. The
status bar on the last page of a chapter's first file, and on the page after it:

| Contents list | Last page of the first file | First page of the second |
|---|---|---|
| Plain links | Chapter 3, 9/33 | Chapter 3, 10/33 |
| Chapters on a second level, plain links | Chapter 3, 9/33 | Chapter 3, 10/33 |
| Case C, an anchor at the top of the file | Chapter 3, 9/9 | Chapter 3, 1/8 |
| Case A, 3 of 13 files named | Section 10, 9/9 | Section 11, 1/8 |
| Case A, **Create fallback for invalid TOC** off | Chapter 3, 9/9 | Chapter 3, 1/8 |
| Case D, two entries for the first file | Part Two, 9/9 | Chapter 3, 1/8 |

Cases B and E were not tried.

## Which case a book is in

From the book's contents list (`toc.ncx`, or the nav file) and its `.opf` file, which lists the files in reading
order. The book itself is not needed, so nobody has to send one that is under copyright.

1. Count the different files the contents name. Four times that number is less than the number of files in the `.opf`
   file's `<spine>`: case A.
2. Find the entry of the chapter. Its link has a `#`: case C.
3. Another entry names the same file: case D.

The title in the status bar tells a book with few entries (case A) apart. With **Create fallback for invalid TOC** on,
the default (`syntheticTocFallback`), its pages are titled "Section 10", "Section 11". With the chapter's own name on
both pages it is case C (E when the chapter has more than 256 files), or the setting is off. In case D the name usually
changes there as well, from the file's first entry to its last, but only since `bee63f949`: 2.58, the version in #1463,
keeps the first entry's name on both pages.

On a reader with a development build, `STATE` ([../serial-test-api.md](../serial-test-api.md)) gives `page=` for the
file and `chapter_page=` for the chapter. In the second file of a chapter the two are the same number when the reader
has given up. The log line `Chapter span: toc=...` is written only when it has not.

## Possible fix

Each case can be done by itself. C first: it is the smallest, and the counter is wrong there for no good reason.

- **C, the anchor.** Drop the condition when the entry is the only one of its file, which the two lines of case D
  already ask. Pages that stand before the anchor then count to the chapter. That agrees with the title: the status
  bar gives those pages the name of the file's first entry today (`Section::getTocIndexForPage()`,
  `lib/Epub/Epub/Section.cpp:3946`). In seven books with such a chapter, 278 of 283 entries with an anchor lead to the
  very top of their file.
- **A, few entries.** Judge the chapter instead of the book: add the files up when the contents have more than one
  entry and the chapter has no more than a set number of files. The number is a decision. Books with a single entry
  for all their files stay as they are.
- **D, the shared file.** The last entry of the shared file goes on into the files after it, and its first page in the
  shared file has to be known there. `pages.bin` (`lib/Epub/Epub/SpinePageIndex.cpp`) could keep it, two more bytes
  for each file. Not worked out: whether that page is known at each place that writes the entry.
- **B and E** stay as they are.

Move the search for the files out of the activity into a function of its own, next to `ChapterPageSpan.h`. Today no
host test reaches it: `test/chapter_page_span` tests the adding up only.

## Cost

None of this is measured; the figures are read from the code.

- **C and A:** a few lines and no new file format. `pages.bin` has the page count of every file laid out so far,
  whichever case the book is in. When a file is entered, the reader opens and reads `pages.bin` once and looks up four
  sizes, as it does for every other chapter of several files. Nothing more is held in memory. The status bar is
  redrawn once more when a file laid out ahead changes the total.
- **What changes for the reader:** the total carries a `~` until all files of the chapter have been laid out.
- **D:** a new version of `pages.bin`. The old one is started over, and the totals are estimates until the files have
  been opened again.

## To check on a reader

A book of case C on the X3: step over the border between two files of a chapter in both directions. The page number
goes on, the total stays, and the `~` goes away once the next file is laid out. The same for a chapter that begins in
the middle of a file, and for a Markdown book, where a heading inside a file has an anchor
([md-pipeline.md](md-pipeline.md)).
