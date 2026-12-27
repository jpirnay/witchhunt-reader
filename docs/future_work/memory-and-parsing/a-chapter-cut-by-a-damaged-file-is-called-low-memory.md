# A chapter cut by a damaged file is called "low memory"

Part of [Memory and parsing](../memory-and-parsing.md). Planned for: 2.61.

**Open.** A chapter whose text cannot be read to its end is kept with the pages it has, under the mark of a chapter the
memory ran out for. Where the book's file itself is damaged, every new layout ends at the same place, and the note goes
on naming low memory and the settings that save some. None of them helps.

**Why it matters.** Rare: a book copied to the card short, or a bad spot on the card. The advice sends the reader the
wrong way, where copying the book again would do. Since #1432 the last chapter of a cut book no longer counts as read to
its end, so such a book is finished only by *Next Section* or *Mark as read*.

**Where.** `readFailed` in `Section::runBuildParse()` sets `cutForHeap_`, as a parser that ran out of memory does; the
status byte in the section file has one mark for both. The note is drawn in `EpubReaderActivity.cpp`. An error in the
book's markup and the limit of 10,000 pages have notes of their own since #1432.

**Next step.** A mark of its own in the section file (a new `SECTION_FILE_VERSION`, so best together with another change
that needs one) and a text that names the file. The one new try with more memory stays: a card error often passes.
