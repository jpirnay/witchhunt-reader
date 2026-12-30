# A page can say 100 % while the book's last page is still to come

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: 2.61 (R413).

**Open.** The status bar said "1/~1 100%" on the first of two pages, in the book's last chapter. Seen on the X3 on
2026-12-29 (master `505005af4`), at the first open of a test book of one chapter of 1,277 bytes, while the pictures for
the comparison page were taken. The page went to the panel, the layout ended 64 ms later with 2 pages, and 1.4 s after
that the bar still said 100 %. `STATE` said "1/2, 50 %" by then.

**Why it stays.** That the page is not drawn again when the count is known is meant: a refresh of the same text costs
0.5 s on the X3 (the owner, 2026-11-15; `EpubReaderActivity::keepBuildPageOnScreen()`). The bar is right from the next
page turn on. The fault is the estimate.

**Where.** `Section::estimatedTotalPages()` (`lib/Epub/Epub/Section.cpp`) takes the pages so far for all of them once
`activeBuildPercent()` is 100. That is the case as soon as the last piece of the text, up to 1 KB, has been read, before
the parser has laid it out. The pages of that piece, and the last page, which only the parser's `finalize()` makes, are
still to come. In the last chapter `BookEnd::isLastPage()` then calls the last page so far the book's last.

**When.** The page on the screen has to be the last one so far while the last piece is laid out. So mostly page 1 of a
short last chapter, such as "About the author", at its first open.

**First question: can anything else pick up the 100 %?** It decides the rank. From reading the code on 2026-12-29, not
tried:

- **The finished-book screen and the "finished" mark: no.** A turn on during the layout only moves to the next page
  (`stepPageStateLocked()`); the end of the book is looked for once the layout is done, with the real count.
- **A KOReader sync in the background: no.** It waits for the end of the layout (`autoSyncReaderIsQuiet()`).
- **The saved place: yes, in a short gap.** A layout runs in slices. Whoever leaves the book in the pause between the
  last piece of text and the end of the layout has 100 % saved (`savePlaceInText()` takes the same estimate). The
  Library's row then says "Finished" (`progressLabel()` in `BookRowResolver.cpp`), and the sleep screen and the reading
  statistics take the 100 % too, until the book is opened again. The place itself is right, as it is saved by its text.
  A page turn during a layout saves no count, so it is not affected.
- **A KOReader sync asked for by hand, or at closing the book: yes, in the same gap** (`placeForSync()`). The place
  named by its text is right, the percentage is too high, and another device compares by the percentage. On page 1 it is
  too low instead: one page of one counts as the chapter's start.

**Next step.** A host test beside `RelayoutKeepsPlace.AnUnfinishedChapterIsLongerThanItsPagesSoFar`
(`test/epub_pipeline/SavedPositionRestoreTest.cpp`), which leaves out exactly this case (`percent >= 100`). Then count
one page more than there are until `finalize()` has run, and the real number from there on. One page more up to the end
of the whole layout would be wrong the other way: a chapter of one page would say "1/~2", and the bar would keep it.
