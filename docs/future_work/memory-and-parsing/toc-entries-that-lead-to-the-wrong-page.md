# TOC entries that lead to the wrong page

Part of [Memory and parsing](../memory-and-parsing.md).

**Open.** Found while fixing Previous and Next Section on pages that several TOC entries share, in a host test (not
kept); no book with one is known. Of the four cases noted then, one is left.

- **A file without an entry of its own** takes the first entry of the file before it (`lastSpineTocIndex` in
  `BookMetadataCache.cpp`), not the last. Where that file has anchored entries, the title is the wrong one and Next
  Section goes back into it. Next step: keep the last entry of each file; this changes `book.bin`'s content, so its
  version.
