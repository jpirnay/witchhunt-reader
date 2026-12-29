# OPDS and KOSync

Status: open items from the device checks of #534 and #536, and the auto-push's mapping.

## Gutenberg: the OpenSearch description on every feed

Every Gutenberg feed load (root, search, book feed, and their re-fetches) is followed by a fetch of
`osd-books.xml` with its own TLS handshake, about 1.2 s each on the X3. Seen on the device.

- Where: `OpdsBookBrowserActivity::fetchFeed()` resets `searchTemplate` from each parsed feed and,
  when the feed names only a description, calls `fetchOsdTemplate()`. Nothing keeps the template.
- Next step: keep the picked template per server for the session (or in the discovery cache) and
  fetch the description once.

## Gutenberg: "Feed parse truncated some fields (flags=0x4)"

Logged on Gutenberg's root and search feeds (`OpdsBookBrowserActivity::fetchFeed()`). Every list still
renders. `0x4` is `SaxParser::kTruncAttrValue`: an attribute value was cut, most likely a link's `href`.
Titles and summaries are element text, so the flag does not point at them. The parser kept 383 bytes of a
value then; now it keeps up to 2,295 of an address (`kAttrValueMax` in `lib/SaxParser/SaxParserYxml.cpp`), and
nobody has loaded those feeds with it. Next step: load them, and if the line still comes, find which attribute is cut.

## KOSync

- The TLS heap gate on an http URL that redirects to https (`fix(kosync)` in #536) is checked only by
  reading the code: the local test server does not redirect.
- Misleading log labels: plain-http requests are labelled "(session reused)" (`logResponseBody` in
  `KOReaderSyncClient.cpp`), and the http progress PUT logs `tls_mode=handshake` (`logTlsAttemptPlan`).
  Neither knows whether the URL is http.
- **The in-reader auto-push maps the XPath on the heap.** Its pushes (`silentUploadCurrentPosition`,
  `maybeAutoPushInterval`, `maybeAutoPushOnSleep`) take the position from
  `EpubReaderActivity::currentKoPosition` (`src/activities/reader/EpubReaderAutoSync.cpp`), which calls
  `ProgressMapper::toKOReader`, whose `ChapterXPathIndexer::findXPathForVisibleOffset` call passes no
  lent region, so the chapter parse takes its parser state, read buffer and 32 KB inflate ring from the
  heap. On the X3 a chapter over 32 KB may not get its ring (read in the code, not seen on a device).
  The bookmark mapping already parses in the lent secondary framebuffer (`EpubReaderActivity::stepStarredPages()`,
  `ScratchLend`, `StarAnchoring`); the mappers take that region as their `scratch` argument
  (`ChapterXPathIndexer.h`). Next step: lend it for the push's mapping too. The sync screen's own push
  (`KOReaderSyncActivity::computeLocalProgressAndChapter`) maps on the heap as well.
- **A failed card read can hide a newer place in the same chapter.** Planned for: 2.61. The comparison with the server
  needs the text the shown page ends at. `Section::getVisibleTextOffsetAfterPage()` answers the same for the last page
  of a chapter and for a table it could not read, and both callers (`localReadingPosition()` in
  `EpubReaderAutoSync.cpp`, the launch of the sync screen in `EpubReaderSync.cpp`) take it for the end of the chapter. A
  place further on in the chapter then counts as the page shown, and no jump is offered. Found by reading the code. Next
  step: an answer of its own for the failed read, and then the page's start + 1 as its end, which `EpubReaderSync.cpp`
  already uses where the end is not known.

## A comic says nothing about KOReader Sync

Planned for: 2.61. In a comic (`.xtc`) the action KOReader Sync does nothing, and no message says that comics cannot be
synced. A text file does say so. Found by reading the code.

- Where: `XtcReaderActivity::onButtonAction()`, which passes over every action it does not name. The text file's message
  is `STR_SYNC_NOT_FOR_TXT` (`EpubReaderSync.cpp`); it names text files, so a comic needs its own.
- Next step: answer the action with a message. A new text in all languages, unless one wording is found for both.

## Back waits for a catalog server that does not answer

Planned for: 2.61. While a catalog page is loading, Back is looked at only when data arrives. With a server that takes
the connection and then says nothing, the reader answers no key until the time limit. Found by reading the code.

- Where: `OpdsBookBrowserActivity::fetchFeed()`. `SecureHttpClient::setCancelCheck()` already asks during a wait; other
  downloads use it.
- Next step: set the check for the catalog's requests too.

## The kept first page of a catalog

Planned for: 2.61. The first page of a catalog is kept on the card, so that the catalog opens without waiting for the
server.

- It is copied at every opening (`OpdsEntryList::loadFrom()`): a long first page opens later. Next step: read the kept
  file in place.
- Its row "Next page" stays in the language it was written in. Next step: keep a mark for the row and not its text
  (`OpdsBookBrowserActivity`).
