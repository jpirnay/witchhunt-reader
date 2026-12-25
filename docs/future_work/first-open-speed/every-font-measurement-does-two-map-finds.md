# Every font measurement does two map finds

Part of [First-open speed](../first-open-speed.md).

**What is open.** Each measurement looks its font up by ID in a `std::map` (`findOrResolveFont`) and its scale in a
second one (`resolvedBaseScale`). In the X3's profile of the chapter build (2026-12-23) the two maps' finds took about
50 ms: the family map 17.8 ms, `findOrResolveFont` 16.5 ms, the scale map 15.2 ms.

**Why it matters.** A chapter asks for the same one or two font IDs thousands of times in a row. Remembering the last
ID with its family and scale would answer almost every lookup without walking a tree.

**Where.** `findOrResolveFont` and `resolvedBaseScale` (`lib/GfxRenderer/FontLookup.h`), called through
`GfxRenderer`'s `fontMap` and `fontBaseScales`. A memo must be dropped wherever those maps change: `insertFont`,
`replaceFont`, `insertScaledFont`, `removeFont` and the resolver hook that registers a family on a miss. `std::map`
keeps pointers to its other elements valid on insert, but `replaceFont` rebinds an ID in place.

**What was tried.** Nothing yet.

**Estimate.** Up to the ~50 ms the profile shows, on the X3. Byte-level fixes have so far measured more than their
profile share (topic page, "How to measure").

**Next step.** Add a one-entry memo (font ID, family pointer, scale) to `GfxRenderer`, cleared by every map change,
with a host test that a removed or rebound ID is not answered from the memo.
