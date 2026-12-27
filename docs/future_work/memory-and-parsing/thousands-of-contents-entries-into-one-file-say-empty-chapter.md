# Thousands of contents entries into one file say "Empty chapter"

Part of [Memory and parsing](../memory-and-parsing.md). Planned for: 2.61.

**Open.** Before a chapter is laid out, the names of all targets the table of contents has in its file are put into one
block. Where there is no room for it, the layout does not start, and the screen says "Empty chapter", which is wrong.

**Why it matters.** Rare: by calculation about 3,000 entries into one file on an X3.

**Where.** `tocAnchorPool` in `Section.cpp` ("no room for the %u-byte TOC anchor pool"); `STR_EMPTY_CHAPTER` in
`EpubReaderActivity.cpp`.

**Next step.** Small: the message for low memory in this case. Then hold the entries by window: the targets come in the
order of the file as a rule, so the parser needs the next few only, with a pass over the rest where they do not.
