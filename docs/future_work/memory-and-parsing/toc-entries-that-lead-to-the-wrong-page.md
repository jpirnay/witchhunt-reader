# TOC entries that lead to the wrong page

Part of [Memory and parsing](../memory-and-parsing.md).

**Open.** Found while fixing Previous and Next Section on pages that several TOC entries share. Each was seen in a host
test (not kept); no book with one is known.

- **Two entries with the same anchor.** `Section::buildTocBoundariesFromFile` stops at the first entry an anchor
  matches, so the second keeps its initial page 0. Page 0 then carries that entry's title, and Next Section from the
  entry before it goes back to page 0 once. Next step: match every entry with that anchor.
- **A file without an entry of its own** takes the first entry of the file before it (`lastSpineTocIndex` in
  `BookMetadataCache.cpp`), not the last. Where that file has anchored entries, the title is the wrong one and Next
  Section goes back into it. Next step: keep the last entry of each file; this changes `book.bin`'s content, so its
  version.
- **An entry whose file is not in the book** is taken for spine 0 (`Epub::getSpineIndexForTocIndex`), so a step onto it
  goes to the start of the book. Next step: pass such entries.
- **A row's id in a table of plain cells.** Only one id waits for a place at a time (`pendingAnchorId`), and a cell
  without a block in it gives none, so each row's id replaces the one before and TOC entries for those rows fall to
  page 0. With a `<p>` in the cell the ids are kept.
