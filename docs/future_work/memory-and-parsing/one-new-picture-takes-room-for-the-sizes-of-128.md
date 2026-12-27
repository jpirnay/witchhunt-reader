# One new picture takes room for the sizes of 128

Part of [Memory and parsing](../memory-and-parsing.md). Planned for: 2.61.

**Open.** While a chapter is built, the sizes of pictures the book has not met before wait in memory until the build's end
(`EpubImageManifest::added_`). The first of them takes room for 128, 1,536 bytes on the heap, however few the chapter
has. Only where there is no such block is it room for 32, 384 bytes.

**Why it matters.** A little memory at the time a build needs it most, 1,152 bytes in a book of few pictures. Nothing
fails for it, and it is fixed in size: before #1381, 12 bytes for every picture stayed for as long as the book was open.

**Where.** `EpubImageManifest::insertEntry()`, `kAddedRecords` and `kFewAddedRecords` in
`lib/Epub/Epub/EpubImageManifest.cpp` and `.h`.

**Next step.** Start with room for 32, and take the 128 when they are full. Where the larger block is refused, write the 32
to the card and go on with them, as now. No format changes. The CI job `alloc-counts` shows the gain: with #1381 the
heap peak of *Moby-Dick* rose by 1,328 bytes, in both modes.
