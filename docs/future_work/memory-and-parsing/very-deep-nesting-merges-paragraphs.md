# Very deep nesting merges paragraphs

Part of [Memory and parsing](../memory-and-parsing.md). Planned for: no release set.

**Open.** Elements nested more than 64 deep are not reported to the layout, so paragraphs and styles run together there.
Past about 400 the rest of the chapter is missing, and the reader says so.

**Why it matters.** Hardly: the deepest book known has 48.

**Where.** `kMaxDepth` and the stack of names in `lib/SaxParser/SaxParserYxml.cpp`.

**Next step.** Nothing until a book is found. Then count the depth of what is too deep and report its paragraph breaks,
so that only the styles are lost.
