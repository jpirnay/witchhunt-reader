# HTML elements are listed in five places

Part of [Code quality clean-up](../code-quality-clean-up.md). Planned for: 2.61 for the fault named here; the
clean-up itself after 2.60, not picked yet.

**Open.** The chapter parser, the page preview, the book search, the table measuring and the heading search each have
their own list of which elements start a block, are a heading or have no end tag. The rule for an unknown entity stands
three times. All must agree, because places in a chapter are counted in characters.

**Why it matters.** They do not agree. One fault goes away with it: **a search for whole words misses a word beside
`<center>`, `<main>` or `<details>`** when no blank stands between the tags, because the search does not know these as
blocks. Rare.

**Where.** `BLOCK_TAGS` and its neighbours in `ChapterHtmlSlimParser.cpp`, `isBlockElement()` in `BookSearch.cpp`,
`PagePreview.cpp`, `TableColumns.cpp`, `HeadingCarry.cpp`, `SaxParserYxml.cpp`.

**Size and risk.** About 120 lines less. Medium risk, and it needs a new `SECTION_FILE_VERSION` where a list changes.

**Next step.** One table from an element's name to its properties, one function for entities, and a test that runs one
document through all of them. The parser then looks each tag up once, which should save time on the X3 and X4; measure
it.
