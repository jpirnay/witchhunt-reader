# Library

Status: open items from the Library work (#426; design in `docs/design/library-index.md`). The screen and
the index ship without these. Each change must end flash-negative or name what it buys. Re-measure the
`default` build (X3, X4) before relying on a budget: [design/lto.md](../design/lto.md) gives 6,156,289 B of the
6,553,600 B app slot on 2026-12-07, the build that brought link-time optimisation.

## Measure a large card

A 25-book card was measured first (X4: first build 2.5 s, free heap at least 22.4 KB during the build).
The design was budgeted for 2,000 books. On a 3,692-book card an X4 Pro's index walk reached that limit
in 32 s, in the background (#606).

Measured 2026-12-13 on an X4 Pro, 2,000 books (the cap), before the join and publish were buffered:
a first build with 1,900 books never looked up took 24.4 min -- walk 32 s, a lookup 0.45 s rising to
0.82 s (OPF parse ~0.2 s of it), 19 publishes of 2.6 to 29 s. A rebuild after a change that added no
book took 62 and 98 s: walk 30 to 38 s, join about 14 s and each publish as one step, which the keys
waited for (a press 47 s). Switching to Authors took 1.1 s.

Measured 2026-12-15 on the same card and X4 Pro, with the join and publish buffered: a first build (no
index, every book's `details.bin` cached) took 366 s -- walk 71 s, join 3.9 s, the first publish 4.7 s,
the next 20 publishes 0.4 to 0.7 s, and a lookup 65 ms at the start, 120 ms at the end: opening the book
about 23 ms throughout, reading its `details.bin` 32 ms rising steadily to 88 ms (on 2026-12-13 the
lookups rose the same way; the cause is not known). A key press every 4 s was answered in 0.9 s (median),
1.8 s (90th percentile), 5.5 s at worst (during that join and first publish). Updating from an index of
author-key revision 0 took 41.5 s, of which the walk 38 s and the join and publish 1.1 s. In one earlier
run that day, on the code before the publish's larger buffers and with a key pressed every 1.2 s, the
device answered nothing for over 50 s near the 1,900th lookup; its log was lost, and four later runs did
not repeat it.

- Where: the `[LIB]` log lines from `FileBrowserActivity::stepLibraryBuild` (start, walk, each publish,
  done with heap); `scripts/script_profile_mem.sh` for the heap.
- Still to measure: Refresh library, the heap during a build, and an X3 or X4.
- Also check: the screen has no `skipLoopDelay()`, so once input has been idle a second the main loop
  light-sleeps about 50 ms between build steps. If the first build is slow, hold the loop awake while
  New or Authors builds.

## Changes made in a computer's card reader

The index is kept across boots and rebuilt for a reason (design record, "When it rebuilds"). A card
edited in a computer is noticed only when the Books tab lists a book the index does not hold, or finds
one first in a folder it lists. A removal, a book moved to another folder, or a book added to a folder
that already has some and that nobody opens goes unnoticed until Refresh library. So does everything
when only New or Authors is opened.

- Where: `LibraryFreshness::checkListedBook`, `FileBrowserModel::load`.
- Ideas: compare the path the index holds with the listed one, for a moved book (a blob read a book);
  let the folder's own SD index signature (`FileIndex`) vote, for a removal.

## Build failures are silent

A build that fails (a write error, out of memory, no framebuffer to lend) logs, without telling the
reader; it runs again on a later New or Authors visit while a reason to build holds (next item).

- Where: `FileBrowserActivity::stepLibraryBuild`.
- Next step: show a message once per boot when a build fails.

## The walk writes a record per card call

The walk stages each book with two small writes, to `stage.bin` and `paths.bin`, between directory reads,
one card call each. For 2,000 books on an X4 Pro it took 30 to 38 s in most runs, but 65 and 71 s in two
runs on 2026-12-15 between runs of 33 and 38 s, with the same walk code: now most of a rebuild. The join
and publish read and write through buffers (`library::StreamBuffer`); the walk has no lent framebuffer,
so its buffers would come from the heap for the whole walk.

- Where: `LibraryBuilder::walkStep`, `stageBook`.
- Next step: two 2 KB `BufferedFileWriter`s held by the builder through the walk, if the X3's heap
  allows; measure the walk before and after.

## A book whose lookup fails is tried at every build

A book whose author cannot be read (a damaged zip: "EOCD signature not found") stays pending, and every
build looks it up again and publishes once more for it: 9 to 29 s of a rebuild on a 2,000-book card,
before publishes were buffered.

- Where: `LibraryBuilder::resolveStep` (a failed resolve leaves the record pending), `resolveAuthor`.
- Next step: record a lookup that failed for good (not for want of memory) as Unknown author, so it is
  not asked again until its signature changes.

## An interrupted build resumes only after a card change

A build that stops early -- the screen left (opening a book is enough), a failure, no framebuffer to
lend -- runs again on the next New or Authors visit only if `LibraryFreshness::stale` still finds a
reason. A build started for a missing index, the other hidden-files setting or Refresh library leaves
none once it has published: the index is valid, matches the setting, and there is no change marker. The
authors it had not looked up yet stay under *Not yet indexed* until the card changes. On a first build
of a large card, leaving before the last author is read leaves Authors that way.

- Where: `FileBrowserActivity::onExit` (its comment says the next visit walks again),
  `stepLibraryBuild`, `LibraryFreshness::stale`, `LibraryStaleness::Facts`.
- Next step: make unresolved authors a reason to build. Pending authors file last, so the index's
  last author record having `library::AUTHOR_PENDING` says so in one read; add a case for it to
  `test/library_index/LibraryStalenessTest.cpp`.

## New's covers wait for every author

The screen gives the lent framebuffer to one job at a time: titles, then the build, then covers. So on a
first build of a few hundred EPUBs, New shows title cards until the last author is read, though New does
not depend on authors.

- Where: `FileBrowserActivity::loop`, `stepLibraryBuild`, `generateCovers`.
- Next step: let the page on screen take its covers between Resolve steps (after the first publish),
  or pause the build while New's page lacks covers.

## Author lists

- **An author with more than 200 books** -- and on a large first build the *Unknown author* and *Not
  yet indexed* groups -- keeps the index's order, which is identity-hash order and looks random
  (`FileBrowserModel::orderAuthorBooks`, `MAX_ORDERED`). Cheap fallback: order by `pathOff`, which
  groups by folder.
- **Remove inside an opened author** deletes the book, but its row stays until the rebuild the removal
  starts finishes (`FileBrowserModel::openAuthor` does not check each book exists). The same after Mark
  as read has moved a book to `/COMPLETED`: until then its row has the old path.
- **Move to folder and New folder** are not offered on New and Authors
  (`FileContextMenuActivity`: a fixed-order list returns before them): `moveToFolder` appends the
  row's entry, which is a path on those lists. Offer them once it appends the file's name.
- **A corrupt author record**: `FileBrowserModel::openAuthor` reserves `author.count` slots unchecked;
  clamp it to `bookCount - firstBook` first.
- **A frame drawn mid-publish** can show Authors empty: the index is released before the publish and
  reopened by the reload after it (read in `stepLibraryBuild`, not seen on a device).

## Sidecar matching is case-sensitive in the walk

The walk pairs a book with its `.opf` by an exact stem hash and accepts `.opf` / `.OPF` only, while
`SidecarFiles` finds a sidecar through the card's case-insensitive lookup. A `Book.opf` beside
`book.epub` gets no signature, so editing it does not send the book's author back through `details.bin`
until something else changes. `docs/sidecar-files.md` ("When changes take effect") describes this for
readers.

- Where: `LibraryBuilder` (`stemHash`, `isMetadataSidecar`, `sidecarFor`).
- Next step: fold the stem before hashing, as `SidecarFiles` matches.

## Cover thumbnails' midtones (matcha-reader #487): decide

1-bit cover thumbnails are dithered (Atkinson) with gamma off and contrast 1.15 (`GAMMA_CORRECTION` and
`CONTRAST_FACTOR` in `lib/GfxRenderer/BitmapHelpers.cpp`). matcha lifts the midtones (gamma 0.75) before
dithering, which makes dark covers lighter in the 1-bit thumbs. A taste choice: here it would need a
thumb-only flag, since the same `Atkinson1BitDitherer` also dithers page images
(`JpegToFramebufferConverter.cpp`); old thumbs stay until they are made again; a 256-byte flash table.
matcha-reader #487, Eszter Schuffert (eszter007).

## Tests

- The Home-entry migration in `JsonSettingsIO::loadSettings` (old `showBrowseFilesOnHome` /
  `showRecentBooksOnHome` keys) has no host test; only `libraryOnHomeFromLegacy` has. No host target
  links `JsonSettingsIO.cpp`.
- `test/file_browser_model` covers `FileBrowserModel`'s folder listing, search and the streamed Recents
  only. Its Authors side has no host test and no host harness links `FileBrowserActivity`: tab
  switching, the Authors drill-in, return hints and the selection kept across a republish were checked
  on a device only.

## A tap does not stop a search in all folders

Planned for: 2.61. "Searching..." can stand for up to half a minute with a few thousand books. The Back key stops the
search, a tap on the Back button at the foot of the screen does not. Found by reading the code.

- Where: `FileBrowserActivity::startSearch()`.
- Next step: ask `ButtonHintStrip::takesTapFor()` where the key is asked.

## A BMP cover beside the book is copied without looking whether the card took it

Planned for: 2.61. A `.bmp` cover that already fits its place is copied into the book's cache folder as it is. If the
card takes only a part of it, for example because it is full, the short copy is handed on as a good one. The next
time it is recognised as incomplete and made again, so nothing stays wrong for good. Found by reading the code.

- Where: `ReaderActivity::convertSidecarToBmp()` passes over what `dst.write()` and `dst.close()` answer.
- Next step: `Storage.copyFile()`, which removes a failed copy, as the function of the same name in
  `FinishedBookActivity.cpp` does. The check that the picture fits stays before it.

## A cover taken out of a book is kept without looking whether the card took it

Planned for: 2.61. Home and the Library take a book's cover out of the file in small steps. If the card takes only a part
of it, because it is full or after a card error, the file is still renamed to `cover.img` as if it were whole. A short
one is taken out again later. One that lacks a part in the middle but has its end mark counts as whole: the cover then
stays damaged or missing until the book's cache is deleted. Found by reading the code.

- Where: `ReaderActivity::CoverExtractSession::continueStep()` passes over what `dst_.write()` and `dst_.close()` answer,
  and does not compare the length with the entry's.
- Next step: remove the `.part` file and return `Status::Error` after a failed write or close or a wrong length, as
  `Epub::extractItemToFileOnce()` does. Together with the item above: the fault is the same.

## A PNG cover cut short by an older firmware is not taken out again

Planned for: 2.61. Before 2.60 a cover could be written under its own name, `cover.img`, and a power cut left a part of
it. Home and the Library do not repair such a file when it is a PNG: the book has no thumbnail there, and they try the
same file again at every visit. Book Info, the screen at the end of a book and the sleep screen with the cover do
repair it. A JPEG is repaired everywhere. Found by reading the code.

- Where: `beginPngThumbSessionImpl()` in `ReaderActivity.cpp` looks only at the first bytes of `cover.img`. The decoding
  fails, and `CoverThumbLoader::step()` then gives up (`afterSessionFailure_`) before it comes to the extraction.
- Next step: ask `Epub::coverImageCachedValidOnly()` there, so that a short file goes on to the extraction, as a JPEG's
  does. A test in `test/cover_thumb_loader` (#1452).

## Remove from Recents says nothing when the card fails

Planned for: 2.61. When the card fails to read the list or the book's entry, the book stays in Recents after the
question was answered with yes, and nothing says why. The same when a finished book should leave the list by itself.
Found by reading the code.

- Where: `RecentBooksStore::removeBook()` returns nothing and passes over a failed read. Its callers are
  `FileBrowserActivity` and `applyFinishedBookSettings()` in `FinishedBookActivity.cpp`.
- Next step: return whether it was removed, as `ReadingStatsStore::removeBook()` does, and show the message for a failed
  save.
