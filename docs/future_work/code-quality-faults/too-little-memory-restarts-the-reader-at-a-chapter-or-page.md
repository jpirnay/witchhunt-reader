# Too little memory restarts the reader at a chapter or page

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: after 2.60, not picked yet.

**Open.** Three places end in a restart when a small piece of memory is refused, although the code around them can go on
without it:
- five `std::make_unique<Section>` in the reader;
- the objects of a page that is loaded from the card, and the room for its list (up to 4 KB);
- the parser's text block: after a refusal, a `<br>` or a line feed in `<pre>` uses the null pointer.

Found by reading the code (2026-12-27); not seen on a reader.

**Why it matters.** Low: the pieces are small, and the work that follows needs far more. It takes a heap that is nearly
used up, on the X3 or X4.

**Where.** `stepBackgroundSectionBuild()`, `buildSection()` and `drawCurrentPageToBuffer()` in `EpubReaderActivity.cpp`;
the `deserialize()` functions in `lib/Epub/Epub/Page.cpp`; `ChapterHtmlSlimParser::startNewTextBlock()`,
`lineFeedBlockStyle()` and `setup()`.

**Next step.** `makeUniqueNoThrow` with a check, `heapReserveFor` before the lists, and `stopForHeap()` for the text
block, each with a fault-injection test as `PageHeapTest.cpp` has. The parser's strings are a page of their own:
[Throwing allocations left on the section-build
path](../memory-and-parsing/throwing-allocations-left-on-the-section-build-path.md).
