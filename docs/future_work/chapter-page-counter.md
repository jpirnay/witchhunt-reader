# The chapter page counter

Status: open, planned for 2.61. The case reported in #1463 (X4, 2.58), a chapter whose entry in the contents has an
anchor, is fixed for 2.60 (#1467). Two cases are left. Both were found by reading the code and seen on an X3 with
made-up books (2026-12-28 and 2026-12-29).

## What one sees

A book can split one chapter over several files. In the cases below the status bar's page counter starts again at 1 in
the middle of the chapter. The chapter progress bar and the page number in the reader's bars take their numbers from
the same place (`chapterPageDisplay()`). The text, the reading place, the book percentage and the jump to the next
chapter are right.

Since #325 the reader adds up the files of a chapter (`ChapterPageSpan`, `SpinePageIndex`). Which files those are, it
asks `ChapterBounds::of()` (`src/activities/reader/ChapterBounds.cpp`). That gives up, and the counter stays per file,
in these cases:

| Case | Where | Condition |
|---|---|---|
| Few entries | `ChapterBounds.cpp:11` | The contents name fewer than a quarter of the book's files (`Epub::hasReliableToc()`), or the file stands before the first entry |
| Shared file | `ChapterBounds.cpp:19`, `:20` | The chapter's first file has more than one entry, such as "Part One" and "Chapter 1" |
| Out of order | `ChapterBounds.cpp:13` | The entry's file is not in the book, or stands behind the one on screen. Not tried |
| Very long chapter | `ChapterBounds.cpp:29`, `:31` | More than 256 files (`MAX_FILES`). Meant so: such an entry is a part, not a chapter. Not tried |

How often it happens: of 80 books looked at, 66 have a chapter of several files. Few entries is the case in 29 of them,
and 21 of these have a single entry for the whole book, where a count per file is the better one. A shared file is in 1.
Counted with a script from the contents lists, not with the reader's own parser.

## Seen on an X3

Made-up books with the same text: 13 files, three chapters of four files each. Only the contents list differs. The
status bar on the last page of a chapter's first file, and on the page after it:

| Contents list | Last page of the first file | First page of the second |
|---|---|---|
| Few entries, 3 of 13 files named | Section 10, 9/9 | Section 11, 1/8 |
| The same, **Create fallback for invalid TOC** off | Chapter 3, 9/9 | Chapter 3, 1/8 |
| Shared file, two entries for the first file | Part Two, 9/9 | Chapter 3, 1/8 |

## Which case a book is in

From the book's contents list (`toc.ncx`, or the nav file) and its `.opf` file, which lists the files in reading
order. The book itself is not needed, so nobody has to send one that is under copyright.

1. Count the different files the contents name. Four times that number is less than the number of files in the `.opf`
   file's `<spine>`: few entries.
2. Find the entry of the chapter. Another entry names the same file: shared file.

On a reader with a development build, `STATE` ([../serial-test-api.md](../serial-test-api.md)) gives `page=` for the
file and `chapter_page=` for the chapter. In the second file of a chapter the two are the same number when the reader
has given up. The log line `Chapter span: toc=...` is written only when it has not.

## Possible fix

Each case can be done by itself. `ChapterBoundsTest` (`test/epub_pipeline`) has both as they are now.

- **Few entries.** Judge the chapter instead of the book: add the files up when the contents have more than one entry
  and the chapter has no more than a set number of files. The number is a decision. Books with a single entry for all
  their files stay as they are. A few lines, no new file format.
- **Shared file.** The last entry of the shared file goes on into the files after it, and its first page in the shared
  file has to be known there. `pages.bin` (`lib/Epub/Epub/SpinePageIndex.cpp`) could keep it, two more bytes for each
  file. Not worked out: whether that page is known at each place that writes the entry. It needs a new version of
  `pages.bin`: the old one is started over, and the totals are estimates until the files have been opened again.

None of the cost is measured. Nothing more is held in memory in either case.

## To check on a reader

Step over the border between two files of such a chapter in both directions, on the X3. The page number goes on, the
total stays, and its `~` goes away once all files of the chapter are laid out.
