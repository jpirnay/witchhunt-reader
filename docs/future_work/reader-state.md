# Reader state

Status: open items as of 2026-11-23, from the reader-menu and page-save work (PRs #539, #540, #541), with bookmarks and
the link stack added after #785 and #787, and the reading profiles after #1314. The page-save items were found by
reading the code and have not been seen on a device.

## Mark as read can be overwritten by an older page save

`MARK_AS_READ` in `EpubReaderActivity::onReaderMenuConfirm()` writes the 100 % record while the
page drawn before the menu opened may still sit in `pendingProgressSave` (the menu was on top, so
`loop()` had not flushed it). If the reader comes back after the finished-book screen, `loop()`
writes that page over the 100 % record. The end-of-book Next in `loop()` can in principle do the same.

- Next step: drop the posted save (`pendingProgressSave.pending.exchange(false)`) where those two
  write the 100 % record, as the heap-recovery restart's live branch (`saveStateForRestart()`) already does.

## Menu actions after a layout change in the same visit

A real layout change in the reader menu (font, size, …) drops the section before `onReaderMenuConfirm()` runs the
chosen action: the menu's result applies `applyBookReaderOverrides()`, whose `relayoutWithChangedSettings()` ends in
`resetSectionKeepingPosition()`. Since #540 an untouched menu no longer does this, but after a real change:

- Dictionary, Bookmark Page (`STR_STAR_PAGE`) and Show page as QR silently do nothing
  (`openDictionary()` and `toggleStarOnCurrentPage()` return without a section).
- Go to % starts at 0 %; Go to printed page pre-fills the lowest label; Select Chapter preselects
  the spine's first entry.
- Where the change makes Publisher Fonts apply to a book not examined yet, the book is opened again and the action is
  dropped.
- Next step: take the position from `navTarget` (as `launchKOReaderSync()` does since #540), or
  run position-reading actions before the relayout.

## Front matter skipped after a first-open pull

`EpubReaderActivity::onEnter()` skips the front matter on a book's first open (no `progress.bin`) after
`applyPendingSyncSession()` has run, so a first open whose remote position is in spine 0 is moved to
the text start. Rare.

## `CMD:REBOOT` drops a posted page save

`CMD:REBOOT` → `silentRestart()` (`main.cpp`) skips `onExit()` and loses a save still posted. Test API only; a
device test should `IDLE` after a page turn before rebooting.

## Bookmarks after a relayout: what is left

Each bookmark (a "starred page" in the code: `BookmarkStore`, `StarAnchoring`) keeps the KOReader XPath of its page's
first text, that text's visible-text offset with the section format it was counted under, and the layout it was counted
in (`bookmarks.bin`, [../file-formats.md](../file-formats.md)). It moves onto its text in another layout, at idle
(`EpubReaderActivity::stepStarredPages()`, [../background-rendering.md](../background-rendering.md), *Starred pages*).
Left over:

- **Global Bookmarks shows old page numbers.** Its labels print the stored page (`GlobalBookmarksActivity`, the row
  label for a bookmark with no name). A bookmark moves only when its chapter is open in the reader
  (`StarAnchoring::settleKnown()`), so after a font or size change the list names the old page until that chapter has
  been visited. The jump itself lands right: it goes by the stored offset while its section format stands
  (`StarAnchoring::knownOffset()`), otherwise by the XPath (`starJumpTarget()`). Next step: show the chapter and
  position instead of a page number, or resolve the label when the list opens (a chapter parse per moved bookmark).
- **A rebuild in the same layout is not noticed.** A bookmark counts as standing when the section's layout
  fingerprint and its page count both match (`standsIn()` in `StarAnchoring.cpp`). A rebuild that keeps both but
  breaks its pages elsewhere leaves bookmarks on their old page numbers. Next step: compare the page's visible-text
  offset (`Section::getVisibleTextOffsetForPage`) with the stored one when the chapter loads.
- **A bookmark picked in Starred Pages can do nothing.** Planned for: 2.61. The jump is left out when the bookmark is in
  the chapter on screen and its page number is the page shown, but that number can still be of an older layout. It lasts
  until the reader is next idle, when the chapter's bookmarks are moved onto their text. Found by reading the code. Next
  step: compare the numbers only where the bookmark stands in this layout (`EpubReaderActivity::onReaderMenuConfirm()`,
  `STARRED_PAGES`; `standsIn()` in `StarAnchoring.cpp`).
- **The X3 has not run it.** The parse borrows the secondary framebuffer at idle (`ScratchLend` in
  `stepStarredPages()`); device results so far are Murphy and Picco. On the X3, check a large chapter's `STAR` parse
  time and the ghosting of the next page turn after a bookmark is named.

## Publisher Fonts that only the language's profile turns on are examined on the heap

`ReaderActivity::onEnter()` decides on the Indexing box and lends the framebuffer before the load, but a book with a
metadata sidecar has its language, and with it the profile that is the default for the language, only after the load.
Where that profile alone turns Publisher Fonts on and the book was opened before without them, `BookFonts::prepare()`
therefore runs after the load without the box, and takes its inflate ring (up to 32 KB) from the heap. When that does
not fit, the book keeps the reader's font and the next open tries again; after three failed attempts the book counts as
one without fonts (`kMaxAttempts` in `BookFonts.cpp`). Found by reading the code. It matters on
the X3 and X4 only: the other boards have PSRAM.

- On the X3 (2026-12-26, #1314) it fitted for a 38 KB book with one font of its own: found and used on the first open,
  and the lowest free heap of that open was 50 KB.
- Next step: only if a larger book fails there, lend the framebuffer for this call too.

## Several layout changes in a row, before the chapter is laid out

What is left for a book whose size or spacing changes again while the chapter is still being laid out for the change
before. The page on screen is right in all three.

- **After turned pages, `section->currentPage` is the page from before the turns** (size changed, pages turned, size
  changed twice more). A bookmark set at that moment goes to that page, and the status bar counts from it until the next
  turn. Found by reading the code. Next step: look the page up by the previewed page's text offset in the section just
  loaded.
- **A page with only a picture can be left for the text after it** when its size changes and the reader turns before the
  new layout has reached the page: `aimAtPreviewedPlace()` makes its target without the picture's number. Found by reading
  the code.
- **Several pictures on one page.** In a run of pages with only pictures, where some pages hold more than one, the reader
  can come up a few pages off within the run while the chapter is still being laid out (#1316). `picturePageOf()` counts
  pages, and another layout has other pages. Next step: name the picture itself in the target, as a turn from a previewed
  page does (`EpubNavigationTarget::turnOff()`).

## Paragraph indentation in a reading profile

Asked for in discussion #1276. A profile holds margins, alignment and paragraph spacing, not the indentation, which is
still one setting for all books.

- Next step: decide, then add the field to the profile's values and to its record in `profiles.bin`.

## Back after a TOC, bookmark or percent jump (CrossPoint #4239): decide

The link Back stack (`EpubLinkBackStack.h`, persisted in `linkstack.bin`) is pushed when a link is followed and, once,
when a book search shows its first hit (`EpubReaderActivity::pushLinkOrigin()`), and is never cleared by a jump from the
table of contents, a chapter skip, Go to % or a bookmark. Back then still returns to an older link's origin. Choices:
(a) keep that (today), (b) clear the stack on such a jump (upstream), or (c) push the jump's origin, as KOReader's "go
back" does. The return-on-backlink part of the PR we have (`EpubLinkBackStack::returnDepth`). crosspoint-reader #4239,
Erica Jensen (@hooligan333).

## The Profile row does not say that the profiles cannot be read

Planned for: 2.61. When `profiles.bin` cannot be read, the reader menu's Profile row offers only Automatic and None, and
the book's own profile is not shown. The Settings screen and the Next Profile action say so since #1384. Found by
reading the code.

- Where: `item()` and `label()` in `src/activities/reader/ProfileRow.cpp`; `ReadingProfiles::unreadable()` knows it.
- Next step: a last entry that cannot be chosen, or the row's value, with the text of #1384. No new translation.

## A renamed book can lose sight of its reading history

Planned for: 2.61. When a book is renamed to a name that already has a reading history, its place and bookmarks move,
but its history stays under the old name and is not shown (left by #1383).

- Where: `ReadingStatsStore::renameBook()` answers `Failed` on purpose, and `BookRelocation::bookMoved()` only logs it.
- Next step: decide whether the two histories are added up or the history of the book that was opened wins, as #1383
  does for the place.

## The printed page on the sleep screen can come from another layout

Planned for: 2.61. The sleep screen's book information can show a printed page number that is a few pages off. It takes
a record without a saved printed page (an older record, one after a sync or after a jump to a bookmark) and a chapter
that is on the card in several layouts. Found by reading the code.

- Where: `Section::getPrintedPageLabelFromCache()` takes the first file of the chapter it finds. The files share the
  printed pages, but not the page numbers these stand on. Called from `SleepActivity.cpp`.
- Next step: take the file whose page count is the one in the record, or show no number.

## Printed pages listed only in a book's NCX

Planned for: 2.61. A book can hold two tables of contents, a navigation document and an NCX. When only the NCX lists the
printed pages, "Go to printed page" is missing: the NCX is read only where the navigation document names fewer than half
of the chapters ([../epub-toc-navigation.md](../epub-toc-navigation.md)).

- Where: the choice between the two in `Epub::load()` (`lib/Epub/Epub.cpp`); tests in `TocSourceTest`.
- Next step: read the NCX for its page list alone when the navigation document has none, and measure what that adds to a
  first open. An NCX of 117 KB took about 240 ms on the X3.

## Layout sheet: a slow preview near the end of a long chapter, and pages that differ

Planned for: 2.61.

- **Slow.** At 95 % of a chapter of 350 KB the preview page took 1.45 s (measured on the X3, #1329). The search for the
  place is in `EpubReaderLayoutPreview.cpp`; the processor goes in and out of low power between its steps. Next step:
  keep it at full speed for the search, then measure again.
- **Pages that differ.** In rare cases the previewed page begins or ends a line away from the page that is then laid
  out: 75 pages in the test books after #1374 (`PagePreviewTest`, `PreviewTurnTest`). Next step: sort the 75 by cause.

## One push too many after a sleep

Planned for: 2.61. A book put to sleep right after a jump to a search hit or a bookmark sends its place to the KOReader
server, and once more after the next wake. The place it sends is right. Found by reading the code.

- Where: `EpubReaderActivity::maybeAutoPushOnSleep()` hands over a stand-in page number while the chapter is not laid
  out, and `AUTOSYNC_STATE.markSynced()` keeps that number.
- Next step: note such a push without a page number, as the sync screen does since #1372.

## Not run on a reader: a place or a profile that cannot be read (#1368)

The printed page while the saved place could not be read, and "profile not saved". Both need a card that fails, and the
test command for that damaged a test card once. Host tests cover them.

## A save that fails on the way into sleep is not told

Planned for: 2.61. When the card refuses to take a setting, a place or a bookmark, the reader says so once. A save that
fails while the reader goes to sleep is not told: the note of it is in memory that the sleep clears. After the wake the
book can be on an older page without a word. Found by reading the code.

- Where: `FailedSaves` (`lib/FsHelpers/FailedSaves.h`), told by `tellOfFailedSave()` in `main.cpp`, from the main loop
  only.
- Next step: carry the note through the sleep, in RTC memory or NVS and not on the card that refused, and tell it after
  the wake.

## A failed card read takes a chapter's printed page numbers for one visit

Planned for: 2.61. When the card fails to read the place of the printed page numbers while a chapter is opened, the
chapter has none until it is opened again: the status bar and Go to printed page do without them, and nothing says why.
Nothing is written from it, so the next opening finds them. Found by reading the code.

- Where: `Section::findPageLabelMap()` (`lib/Epub/Epub/Section.cpp`) forgets the numbers first and returns at a refused
  seek or read just as for a chapter without any.
- Next step: tell the two apart, and look again at the next question for a number.

## A restart right after a chapter was laid out forgets the jump into it

Planned for: 2.61. After a jump (contents, link, percent) into a chapter that has to be laid out first, the X3 and X4
can lack the memory to take the display buffer back, and restart. When that happens right after the layout ended well,
the book opens at the place before the jump. No saved place is lost, only the jump. Found by reading the code.

- Where: `EpubReaderActivity::buildSection()` asks `maybeRestartForFragmentedHeap()` before the jump's target is
  resolved to a page. `saveStateForRestart()` then saves nothing of it: `savePlaceInText()` returns at a section without
  a build under way, as if the reader were in it already.
- Next step: let `savePlaceInText()` save the target as long as `navTarget` is not resolved, also with a finished
  section.

## The end of a book whose last file cannot be read

Planned for: 2.61. Next no longer finishes a book at a last chapter that could not be laid out (#1453), and a last
chapter without text counts as an empty one, at which it does. Two rare cases are left. Both found by reading the code.

- **The last file is missing from the book or cannot be unpacked.** That looks like a card error, so Next stays there
  and the screen after the last page never comes. **Mark as read** ends the book.
- **The last file holds only a picture without a description, and its markup breaks after it.** Without the memory to
  read the picture's size, the chapter counts as empty, and Next ends the book although the picture was not shown.
- Where: `Section::runBuildFinalize()`, where `hasNoText_` is set; `BookEnd::textStillAhead()`.
- Next step: for the first, a check of its own whether the book holds the file at all. For the second, one more
  condition where `hasNoText_` is set.

## A bookmark whose old page number is the page on screen does nothing

Planned for: 2.61. A bookmark can still have the page number of an older layout, after a change of the font or the
margins. When that number happens to be the page on screen, choosing the bookmark in the book's list closes the list and
the reader stays where it is, although the bookmark's text is on another page. Found by reading the code.

- Where: `EpubReaderActivity.cpp`, `MenuAction::STARRED_PAGES`: no jump when the chapter and the page number are those on
  screen. It does not ask in which layout the number was counted.
- Next step: take the numbers as equal only when the bookmark was counted in the layout on screen (`StarAnchor::layout`),
  else go through `starJumpTarget()` as for any other page.

## A failed save is told without saying what was not saved

Planned for: 2.61. When the card refuses a save, the reader says "Could not save to the SD card", once a start. It does
not say whether that was the place, a bookmark, the book's settings or the reading statistics. A book that Recent Books
could not take in is not told at all: it is missing from the list. Found by reading the code.

- Where: `FailedSaves::note()` takes no reason; `tellOfFailedSave()` in `main.cpp` has one text.
  `RecentBooksStore::addBook()` returns nothing, so `OpenBookkeeping::write()` cannot know.
- Next step: let `note()` take what was being saved and name it, and let `addBook()` return whether it worked. New texts
  need every language.
