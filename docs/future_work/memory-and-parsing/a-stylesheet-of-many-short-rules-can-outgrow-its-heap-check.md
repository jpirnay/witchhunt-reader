# A stylesheet of many short rules can need more heap than its check asks for

Part of [Memory and parsing](../memory-and-parsing.md).

**Open.** At a book's first open `Epub::parseCssFiles` compiles a stylesheet if 24 KB plus the size of its file are
free. While it compiles, `CssParser` keeps one entry per selector in `compileSelectorOffsets_`, an `unordered_map` on
the heap, up to 1,500 of them (`MAX_RULES`). An entry's cost does not follow from the size of the file: a selector of a
few letters costs as much as a long rule does, and a list of selectors gives one entry each.

**Seen.** X3, 2026-12-26, master 96631c11e, a test book of 902 selectors in 38,183 bytes: 64,184 B were free after
`book.bin` was written, and the lowest free heap up to the reader's start was 12,912 B. That is some 51 KB, or 57 B a
selector with the parser's own buffers in it, of the 62 KB the check had asked for. Nothing failed, and the next open
read the finished cache.

**Why it matters.** `emplace` has no way to refuse: without memory it calls `abort()`, and the reader restarts. By the
figures above, some 1,200 selectors with less than 33 bytes of CSS each pass the check with 64 KB free and then need all
of it. That is calculated, not seen, and no book is known to do it.

**Next step.** Size S, in its own PR. Ask `HeapFit` before an entry is added and give the compile up when it says no:
`parseCssFiles` then writes no cache, as for a stylesheet skipped on low heap, and the next open tries again. A test
with a heap limit in the host shims. If a real book needs it, a sorted list of hashes and offsets takes far less than
the map.
