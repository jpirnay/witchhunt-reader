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

## A sync right after a jump can send the chapter start

`placeForSync()` (`EpubReaderSync.cpp`) sends the text of the reader's page while its chapter is being laid out. A
target that names no text has none to send until the build has come to it: a link's or a table-of-contents entry's
anchor, a share of the chapter (Go to %), a page turned to before it was laid out. The sync then sends page 0/0.

- Next step: defer the sync until the build has come to the target.

A remote record with a percentage and no usable XPath, applied by such a sync or by the one that runs before a book
opens, lands on the start of its chapter: `ProgressMapper::toCrossPoint()` has no page count to take the share of.

- Next step: hand the share itself to the reader, which knows the count once the chapter is laid out.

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
in (`bookmarks.bin` v4, [../file-formats.md](../file-formats.md)). It moves onto its text in another layout, at idle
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
- **The X3 has not run it.** The parse borrows the secondary framebuffer at idle (`ScratchLend` in
  `stepStarredPages()`); device results so far are Murphy and Picco. On the X3, check a large chapter's `STAR` parse
  time and the ghosting of the next page turn after a bookmark is named.

## Reading profiles that cannot be read look like none

`ReadingProfiles::load()` gives an empty list for a `profiles.bin` it could not read: one of a newer firmware, one it
had no memory for, or a card error (`ReadingProfiles::locked_`). Nothing is lost, as such a file is never written over.
But Settings then says there are no reading profiles and how to make one, Next Profile says "No reading profiles"
(`EpubReaderActivity::pickNextProfile()`), the books are shown without their profiles, and an attempt to save one ends
with "Could not save the profile". A damaged file is another case: what can still be read of it is listed, and the next
change replaces it.

- Next step: a way to ask the object whether it is locked, and a message of its own in the two places. That is a new
  text in 32 languages.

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

## Next Profile's name in a book of one very large chapter

The name of the profile picked with Next Profile shows for two seconds (`ToggleNotice`). In a book with 369 KB in one
chapter, both seen on 2026-12-26 with #1314:

- On the X3 it never shows. The framebuffer is lent to the chapter's build, `ToggleNotice::service()` waits for it, and
  after `kMaxWaitMs` (5 s) it drops the message.
- On the Murphy it stays 12 to 14 s. `takeDownWhenDue()` asks for a frame, but the reader does not draw its page again
  while that chapter is laid out.
- Next step: for the second, a screen hook that owes the build's page (`EpubReaderActivity::oweBuildPageAfterOverlay()`)
  in place of the bare `requestUpdate()`. For the first, show the name before the build borrows the buffer.

## Several layout changes in a row, before the chapter is laid out

What is left for a book whose size or spacing changes again while the chapter is still being laid out for the change
before. The page on screen is right in all three.

- **The page counter is wrong for a few seconds.** Seen on the X3: "27/~21" at the fourth change, and the name of the
  chapter before. `aimAtPreviewedPlace()` leaves `cachedPageCount` at 0 during a build, so the status bar takes the new
  build's own estimate, far too low after a few pages. Next step: `Section::estimatedTotalPages()` of the build given up,
  as `EpubNavigationTarget::acrossRelayout()` does.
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
