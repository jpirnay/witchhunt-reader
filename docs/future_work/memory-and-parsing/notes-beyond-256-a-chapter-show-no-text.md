# Notes beyond 256 a chapter show no text

Part of [Memory and parsing](../memory-and-parsing.md). Planned for: 2.61.

**Open.** With notes shown on the page, the marker of the 257th note of a chapter and of the 2,049th of a book stands
without its text. The note still opens.

**Why it matters.** Annotated classics. Measured in the files of Project Gutenberg (not on a reader): Decline and Fall
has 8,548 notes, The Anatomy of Melancholy 6,816, and up to 533 in one file.

**Where.** `MAX_TARGETS_PER_SPINE` and `MAX_ENTRIES` (`lib/Epub/Epub/FootnotePreviews.h`, with the reasons for both).
The first is memory, about 28 bytes a note while a chapter's notes are looked up; the second is room on the card and the
steps of a lookup.

**Next step.** Look up a chapter's notes in several passes of 256, and let the book's number follow what the index can
address. A full store stays as it is for its book, so decide whether an old one is made again.
