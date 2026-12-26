# Short of heap, a book without rules is measured again

Part of [Memory and parsing](../memory-and-parsing.md).

**Open.** Below the resolver's heap floor a lookup counts as one that may have missed a rule, unless the parser knows
that the book has none (`cacheMissing_`, or a loaded index of 0 rules). The measurements of the body size and of the
book's font load the rules first only when they have a lent region. On the heap a rules cache that holds no rule is
not loaded yet, so the measurement is thrown away as if rules had been missed.

**Why it matters.** Time only: the next open measures the book again. No wrong size and no wrong font. Read in the code,
not seen on a reader.

**Where.** `lowHeapSkips` in `lib/Epub/Epub/BodySize.cpp` and `lib/Epub/Epub/BookFonts.cpp`; `CssParser::resolve`.

**Next step.** Call `loadFromCache()` on the heap path too: for a cache without rules it takes no block for an index.
