# The page laid out alone for a layout change

A change on the reader bars' Layout sheet shows on the page the reader has open before the chapter is laid out again:
that one page is laid out, from its first word, and the bars fold to the row that was pressed so that it can be seen.
The chapter follows behind it, in idle time. This is the record of how that works and where it is not exact. The bars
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
- **The chapter is laid out anew behind the page,** with no Indexing popup, as soon as the page is up, whether the bars
  are still open or not. The next change gives that up and it begins again. Once it is done nothing on the panel
  changes.
- **A turn forward shows the next page from its first unread word,** laid out alone as well, whether the chapter is
  done or not. These pages end a few lines early until one ends where a page of the chapter's own begins; from there
  the chapter's pages go on. A turn back shows the same pages again.
- **Back at the values the tab was opened with,** the chapter's own page is drawn and nothing is laid out, unless the
  chapter has been finished in another layout since: then the page is laid out alone, and the first layout read from
  the card.

## How it works

1. **The place** (`PagePreviewFinder`). The chapter's XHTML, inflated on the card since its build, is read through the
   SAX parser with the layout parser's count of visible text, up to the offset the page starts at
   (`Section::getVisibleTextOffsetForPage()`). What comes out is a position in the file and the start tags of the
   elements open there, each ordered list with the items it has counted. It is looked for once, when the tab opens, in
   idle steps of 15 ms; a press before it is found reads on to the end. No layout, no card writes. A page that starts
   with text begins with the outermost element opened since the text before it. A picture or a rule that stands before
   that text as a block of its own is on a page before, and so is the start of every element open around it; a picture
   in the text's own paragraph (a drop cap) stays with it. So does one that starts a list item, for the page can start
   with the item's marker; not where the place is read on from a page before (item 6).
2. **The page** (`Section::setPagePreview()`). The section's build feeds its parser the document's head, the open
   elements' start tags and then the text from the place on, and stops when a second page has begun. So the CSS, the
   fonts, the hyphenation and the page breaking are the ones every build uses. What belongs above the page break is
   left out: a paragraph's indent and space above, an item's marker, a frame's top edge. Where the book itself ended
   the page before, with a page break or a chapter of the contents list, the space above and blank lines are on this one:
   the chapter's page says so (`Page::startsAtBreak`), and a page laid out alone says it of the one after it
   (`PagePreview::endsAtBreak`). The page goes into a scratch file, `spines/<n>/preview_<spine>.tmp`, removed with the section; no page count is recorded and no cached layout
   makes way for it. The build borrows the second framebuffer, or a block of PSRAM, as every build does
   (`ScratchLend`).
3. **Under the bars** (`LayoutPreview`). The chapter's section stays loaded, in its old layout. `loadShownPage()`
   answers the preview's page or the section's, and every place in the reader that loads the page on screen asks it:
   the render passes, the gray passes, the dictionary, the footnotes, the picture lane. Look-ahead builds and the next
   page's pre-render are off while the section is stale: they would work on the old layout.
4. **The chapter** (`startRelayoutBehindPreview()`). Once the page is up and idle, the section is dropped and the
   chapter laid out anew, sliced as any build, with the page, and the bars over it, left on the glass. Done under the
   bars, it draws nothing (`keepBuildPageOnScreen()`); closing them draws the page with its gray and has the next one
   pre-rendered. A change that comes before that goes back to the last whole layout, which the card still has
   (`goBackToWholeSection()`): the page is then laid out and drawn as at any other change, before the chapter begins
   again. Begun in the same pass, the chapter held the page up by 0.2 s. Three things wait for the bars to close, since
   no press could stop them (`relayoutMayStart()`): a chapter only a blocking build lays out, one whose build just
   failed under the bars, and a glyph store that has to make room first, 1.6 s behind a popup for a wipe. The store's
   table holds 32 faces, and every size of every style takes one.
5. **Landing** (`previewedPageInSection()`, `LayoutPreviewPages`). The new layout's pages start elsewhere, so the page
   on screen lies across two of them. It is numbered as the page *before* the one that holds the next word.
   A turn goes by what comes next. The chapter's text has an offset, and is on the page of that offset. A picture, a
   rule, a table, an item's marker or a picture's name has none of its own: a run of pages can share the one of the text
   after it. It comes right after the last element of the page on screen, so the turn looks for that one on the
   chapter's pages from there on (`EpubNavigationTarget::pageIn()`, `PageElementKey`: a line by its words, a picture by
   its path, a table by its rows), and goes to the page with what follows it. Not found on three pages, or a page not
   read, it goes to the first of them: lines are read twice, and nothing is passed over. Where that page ends with the
   chapter's text all of it was read, as when only the last line is broken otherwise, and it goes to the one after. A
   picture's name that goes on over the page break is told from text by its bracket. A turn back looks for the first
   element of the page on screen in the same way, and goes to the page with what is before it; not found, to the page
   of its first word. A page without text has none, and the page of its offset can be past it: not found, the turn back
   goes to the page of the text before. Such a page starts with an item's marker as a rule, which is like any other, so
   the turn first asks whether the page of the text before ends with one, and goes there. The pages are read once a
   turn, one at a time, and none without 21 KB of free heap. While the chapter is still being laid out, the turn waits
   for the page of the offset.
6. **Turning on** (`turnOnAlone()`). Only where the next page starts with a line of the chapter's text
   (`PagePreview::endsAtText`): every picture before that text is then on this page or before it. A line in the middle of
   a paragraph that starts with a picture's name, or with a footnote's text shown in the line, is not one: the text after
   those words has their offset, and a page begun at that text would leave them out. The place of the next page is read
   on from this one's (`PagePreviewFinder::begin()` with `from`), a page of text and not the chapter from its start.
   Every such page holds one start of a chapter's page. It ends there (`PagePreview::breakAt`) if that leaves it three
   quarters full, and the chapter's pages go on (`LayoutPreview::leadsTo`). If not, its text ends an eighth of the page
   early (`PagePreview::shorter`), which brings the next start that much nearer (`LayoutPreviewPages::endingFrom()`): at
   most six such pages before the last one, where the pages are alike. While the chapter is still being laid out, that is
   given up for the page and begun again; where its pages start is not known then, and the page is a full one. The
   offsets of the pages behind are kept for a turn back (`turnBackAlone()`), 16 of them. A page that holds only a
   picture has no text, so the next one has its offset, and is known by its place, which comes after the picture
   (`PagePreview::pastPicture`). Where it does not, the turn goes to the chapter's own page instead
   (`LayoutPreviewPages::movesOn()`), so that no turn shows the same page again.
7. **Left before that** (`savePlaceInText()`). The book's record then names the text the new layout is built to land on,
   beside the page number of the old one. This holds for any chapter being laid out anew, not only for this one's, and a
   jump into a chapter with no layout yet is saved there too, as a share of it where nothing more is known
   (`EpubNavigationTarget::placeToSave()`). For a
   turn on to what is no text it names the text before that (`awaitedText()`), which is not on a later page. Back at the
   last whole layout (item 4), whose page can be one from before the turns made since, it names the text the page on
   screen starts with (`readingOffset()`).

Where there is no place, the chapter is laid out at each change as before: a chapter still being built when the tab
opens, or one whose text no longer parses to the page's offset. Nor is there one where the search, which goes by the
text before the page, would come to another page: a page that starts with a picture or a rule after another one with no
text between (`EpubNavigationTarget::isFirstAfterText()`), and a page whose first line starts with a small picture inside
a paragraph (`PageStart::losesPicture()`).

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
turn right after the bars had closed took 6.1 s while the chapter waited for that. With the chapter laid out under the
bars it takes 0.9 s once that is done, 10 s after the change here, and 4.1 s when they close 3 s after the change. With
the next page laid out alone it takes 0.8 s at any time. A press in the middle of it shows its page as soon as any
other (0.56 s to the start of the refresh, against 0.58 s). Those figures are with `settings.json` written before the
page was laid out, 0.2 s a step. Written once the page is up (`saveSettingsOncePageIsUp()`), a step takes 0.7 to 0.8 s
from the press to the end of the refresh, 0.43 s of it the refresh. The layout's file is the same, byte for byte, as
one built with the bars closed. The lowest free heap was 13.6 KB, against 11.8 KB for the chapter's first open.

## Keeping the panel clean

Every change draws a whole page with a FAST refresh, over the bars' black tab and button, and FASTs at a stretch leave
traces. The reader's own count of pages (Refresh Frequency) brings a cleaning refresh in time, but a page laid out alone
keeps its number, and a page drawn again under its number was taken for a clock or battery update, which does not count.
`previewIsNew_` tells the two apart. Where a HALF is quick and does not flash (`HalCapabilities::halfRefreshIsGentle()`,
the X3), the page also gets one when the bars close on a changed layout: 0.4 s more, once, for a page that then stays up.
Bars closed without a change close FAST as before. Read from the log of an X3 (2026-12-16), closed mid-layout too; the
traces themselves were not measured.

## Where it is not exact

`test/epub_pipeline/PagePreviewTest.cpp` lays out every page of the test corpus alone, with the settings unchanged, and
compares it with the page of the whole chapter by the place of every word, picture and table row: 1,925 of 2,004 pages
are the same. Of the other 79, 55 are pages inside a paragraph of hundreds of words, whose lines are broken in parts of
it that start elsewhere, and 12 are a table's rows without the header row repeated above them. Four have no place, for a
picture the search cannot tell from another one (above): the chapter is laid out for them. Three lack a picture at their
top, a background picture alone on its page and two in the outer cell of a nested table. The last five differ by an
indent, the space above the first line, the lower edge of a box from the page before, or the text of a `<style>` in the
body, which the chapter printed. The test allows 85 and fails above that. For the reader the difference lasts until the
next turn.

`PagePreview.LeadsBackToTheChaptersOwnPages` turns on from every page of the corpus after a change of the layout, and
puts the pages' words together: 1,908 of 1,913 runs give the chapter's text, nothing twice and nothing left out. The
others are a table's header row, which the chapter repeats above a page's rows, and markup the count of visible text does
not follow. Of the runs that came to a page of the chapter's own, the chapter's end apart, it took 1.5 pages on average,
14 at most, on pages of 9 lines.

The names of the elements do not tell everything about a picture before a page's first text. Where the picture was set
as the line that names it (the placeholder setting, a picture that cannot be read), a change on the page that starts
with that line leaves it out. A picture at the end of a page is shown again on the next one where its own paragraph goes
on with text there.

A turn back can pass over a picture in two cases, and the next turn on shows it: where the same picture, or the same
table row of pictures, stands twice with no text between the two; and from a page without text, where more than three
pages lie between the text before it and the text after, or pages cannot be read.

In one case a turn on does not show it either, for the turn back lands past the page on screen: where that starts with an
item's marker that has a picture after it on the page of the text before, and another marker stands on its own on one of
the next pages.

After the bars close, the page on screen starts with the word it always did and the chapter's pages do not. Laying the
chapter out so that a page starts there would have made the two the same, but every page after it would then depend on
where the reader had been when the size was changed, and no cached layout could be used again.
