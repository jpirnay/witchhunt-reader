# The page laid out alone for a layout change

A change on the reader bars' Layout tab shows on the page the reader has open before the chapter is laid out again:
that one page is laid out, from its first word, and the bars fold to the row that was pressed so that it can be seen.
The chapter follows once the bars close. This is the record of how that works and where it is not exact. The bars
themselves are in [reader-bars.md](reader-bars.md).

Code: `lib/Epub/Epub/PagePreview.{h,cpp}` (the page's place), `Section::setPagePreview()` and
`ChapterHtmlSlimParser::resumeAt()` (the page's layout), `src/activities/reader/EpubReaderLayoutPreview.cpp` with
`LayoutPreview.h` and `LayoutPreviewPages.h` (the reader's side), `ReaderBarsLayout::foldRect()` and
`ReaderBarsController::fold()` (the bars).

## Why

A chapter is laid out from its start, so a change had to lay out every page before the reader's. In a long chapter that
was most of the wait: on the EEGO A4, page 132 of 281, one size step took 7.3 s until the page was up, about 5.2 s of
it for the pages before. Nobody had asked for those: someone stepping through sizes wants to see this page, and each
press threw the chapter's layout away again.

And the sheet with the two bars hides most of the page it changes. On the Murphy it hides all of it.

## What the reader sees

- **A press that lays the page out differently** folds the bars to the row pressed. The row stays where it was, under
  the finger, between two rules; a line of text a rule would cut is covered whole (`PageLineCover`, shared with the
  footnote sheet). Its controls go on working. The rest of the screen is the page in the new layout, starting with the
  word it started with before.
- **A tap on the page, or Up or Down,** brings the sheet and both bars back. Back closes the bars, as always. A line
  under the row says so, in the board's terms (a tap, or the keys on a board without touch). It lies where the next row
  or the tab bar was, so the band is never outside what the whole sheet covered.
- **No fold** for Darkness, which the black and white page under the bars does not show, for a stepper at its end, or
  for a font that waits for the bars to close (the C3 boards).
- **Closed,** the page stays up, with its gray, and the chapter is laid out anew behind it with no Indexing popup. A
  turn before that is done waits for the layout to reach the text it goes to.
- **Back at the values the tab was opened with,** the chapter's own page is drawn. Nothing is laid out.

## How it works

1. **The place** (`PagePreviewFinder`). The chapter's XHTML, inflated on the card since its build, is read through the
   SAX parser with the layout parser's count of visible text, up to the offset the page starts at
   (`Section::getVisibleTextOffsetForPage()`). What comes out is a position in the file and the start tags of the
   elements open there, each ordered list with the items it has counted. It is looked for once, when the tab opens, in
   idle steps of 15 ms; a press before it is found reads on to the end. No layout, no card writes.
2. **The page** (`Section::setPagePreview()`). The section's build feeds its parser the document's head, the open
   elements' start tags and then the text from the place on, and stops when a second page has begun. So the CSS, the
   fonts, the hyphenation and the page breaking are the ones every build uses. What belongs above the page break is
   left out: a paragraph's indent and space above, an item's marker, a frame's top edge. The page goes into a scratch
   file, `spines/<n>/preview_<spine>.tmp`, removed with the section; no page count is recorded and no cached layout
   makes way for it. The build borrows the second framebuffer, or a block of PSRAM, as every build does
   (`ScratchLend`).
3. **Under the bars** (`LayoutPreview`). The chapter's section stays loaded, in its old layout. `loadShownPage()`
   answers the preview's page or the section's, and every place in the reader that loads the page on screen asks it:
   the render passes, the gray passes, the dictionary, the footnotes, the picture lane. Look-ahead builds and the next
   page's pre-render are off while the section is stale: they would work on the old layout.
4. **After the bars** (`startRelayoutBehindPreview()`). Once the page is up and idle, the section is dropped and the
   chapter laid out anew, sliced as any build, with the page left on the glass.
5. **Landing** (`previewedPageInSection()`, `LayoutPreviewPages`). The new layout's pages start elsewhere, so the page
   on screen lies across two of them. It stands for the page *before* the one that holds the next word: a turn forward
   then shows the next word, at the cost of lines read twice, half a page of them on average. A turn back goes to the
   page holding the word before. No text is passed over in either direction (`test/layout_preview_pages`).
6. **Left before that** (`savePlaceInText()`). The book's record then names the text the new layout is built to land on,
   beside the page number of the old one. This holds for any chapter being laid out anew, not only for this one's.

Where there is no place, the chapter is laid out at each change as before: a chapter still being built when the tab
opens, or one whose text no longer parses to the page's offset.

## Measured

EEGO A4, 2026-12-16, *Pride and Prejudice* in Inter, page 132 of 281, from the press to the finished page:

| | before | with the page alone |
|---|---|---|
| size 16 to 17 | 7,264 ms | 1,544 ms, 214 ms of it the page's layout |
| back to 16, the size the tab opened on | not measured | 1,196 ms, nothing laid out |

The rest is the panel's refresh. Margin, line spacing, paragraph gap, alignment, hyphens and the book's style took 1.1 to
1.3 s each. Once the bars had closed, the chapter was laid out behind the page in about 10 s; a turn asked for in that
time waited for it, 4.8 s in one run. A new TrueType family is slower whatever the layout costs: installing a large
Japanese one took 11.5 s of a 13 s press.

Xteink X3, the same day, the same book in Bookerly (TrueType), page 132 of 257: one press on the size took 6,280 ms
before (14 to 16) and takes 916 ms now (14 to 15), 0.14 s of it the page's layout. The other rows took 0.9 s each, and
five presses 0.2 s apart all counted. The page's layout uses about 22 KB of the lent framebuffer, also in a book with
36 KB of CSS, where the heap kept 50 KB free throughout; looking for the page's place holds 8 KB until it is found. A
turn asked for right after the bars had closed took 6.1 s.

## Where it is not exact

`test/epub_pipeline/PagePreviewTest.cpp` lays out every page of the test corpus alone, with the settings unchanged, and
compares it with the page of the whole chapter by the place of every word, picture and table row: 1,925 of 2,004 pages
are the same. The others are of three kinds: a page inside a paragraph of hundreds of words, whose lines are broken in
parts of it that start elsewhere; a table's rows without the header row repeated above them; a picture that shares its
place in the text with the one before. The test allows 85 and fails above that. For the reader the difference lasts
until the next turn.

After the bars close, the page on screen starts with the word it always did and the chapter's pages do not. Laying the
chapter out so that a page starts there would have made the two the same, but every page after it would then depend on
where the reader had been when the size was changed, and no cached layout could be used again.
