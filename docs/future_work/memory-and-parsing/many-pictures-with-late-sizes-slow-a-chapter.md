# Many pictures with late sizes slow a chapter

Part of [Memory and parsing](../memory-and-parsing.md). Planned for: 2.61.

**Open.** A picture whose size comes only after 10 to 29 KB of other data (Photoshop exports) is put on a list on the
card and looked up a second time. That list is read from its start for each such picture, and an entry stays on it until
the chapter is finished. The first layout therefore gets slower with every further one.

**Why it matters.** Not measured, and no book with many of them is known.

**Where.** `EpubImageManifest::findPending()` and `deferFor()` (`EpubImageManifest.cpp`), `images.pending`.

**Next step.** Time a chapter of 300 such pictures. Then take the last entry off again where its picture was resolved at
once, and read the file in larger pieces.
