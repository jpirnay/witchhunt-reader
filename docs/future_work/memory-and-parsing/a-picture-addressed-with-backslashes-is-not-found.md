# A picture addressed with backslashes is not found

Part of [Memory and parsing](../memory-and-parsing.md). Planned for: 2.61.

**Open.** A chapter that names a picture as `src="..\Images\pic.png"` shows no picture. Found by reading the code; not
tried with a book.

**Why it matters.** Rare: only books made by old Windows programs write addresses this way, but then every picture is
missing. The web page's optimizer finds such pictures since #1447, so an optimized copy shows them.

**Where.** `FsHelpers::normalisePath()` (`lib/FsHelpers/FsHelpers.cpp`) splits an address at `/` only, so `..\` is not
taken as a step up. The look-up in the book's ZIP does take `\` for `/` in names (`lib/ZipFile/ZipFile.cpp`), so only
that step is lost.

**Next step.** Take `\` for `/` where an address in a chapter is joined with its folder (`FsHelpers::bookPathOf()`,
`bookPlaceOf()`), with a host test. Not in `normalisePath()` itself without a look at its other callers. Links and
stylesheets take the same way: test them too.
