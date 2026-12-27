# A book may have only 1,500 style rules

Part of [Memory and parsing](../memory-and-parsing.md). Planned for: 2.61.

**Open.** A book has room for 1,500 style rules (`CssParser::MAX_RULES`), shared by all its stylesheets. The rules after
that are missing: later chapters can lose centring, indents and italics. Only the log says so; `rulesTruncated()` knows
it, and so does `lateSheetCut()` for a long stylesheet that was cut, but no screen asks.

The limit is there because memory grows with the rules, twice:
- **While a chapter is built:** a sorted index of 8 bytes a rule, 12,000 bytes at 1,500 rules. The rules themselves are
  read from `css_rules.cache` on the card. (When index and styles all fit into the lent framebuffer, everything is held
  there and nothing is read.)
- **While the stylesheets are compiled,** at a book's first open, with the least memory to spare: the same index and 12
  bytes a rule in `stagedRules_`, 30,000 bytes at 1,500 rules. Without that room the stylesheets are not compiled.

**Why it matters.** Collections of several novels, each with its own stylesheet. Project Gutenberg's Don Quixote
(illustrated) has 3,979 rules in 264 stylesheets (measured in the file); those are copies of three, so probably nothing
shows there.

**Where.** `lib/Epub/Epub/css/CssParser.cpp` and `.h`: `loadRun()`, `lookupRules()`, `mergeIntoRuleBefore()`,
`writeCompiledCache()`. `Section::heapAllowsEmbeddedStyle()`, which asks for 8 bytes a rule. The table in
[Heap and data structures](../../contributing/heap-and-data-structures.md);
[Stylesheet scope](../../design/stylesheet-scope.md).

**Next step.** An idea, nothing of it built or measured. One step, as each half needs the other to lift the limit.

1. *Look the rules up on the card.* The sorted index stays there, and only the hash of every 64th entry is held: 96 bytes
   at 1,500 rules, 1,252 at 20,000. One lookup is a search in that table and one read of 64 entries (512 bytes); entries
   of the same hash can go on into the next 64. The table still grows, at 1/128 of today's size; a second level would
   make it fixed. Books that fit into the lent framebuffer whole stay as they are.
2. *Compile in fixed memory.* Sort runs of a fixed size, write each to the card and merge them. The hash of a rule is
   taken from its selector in the staging file, and only the rules of the block before are held, for
   `mergeIntoRuleBefore()`. More time, at the first open only.

*To settle first:*
- *Time.* An element asks for its tag, each class, each tag with class and its id, and most of these have no rule. A
  chapter asks once for each combination (`cssStyleCache_`), and 256 names without a rule are remembered
  (`negativeRuleCache_`). Measure on an X3, with a book of many classes, whether that is enough. If not: a small filter
  that says "not there" without a read, or the last few blocks kept.
- *Numbers of 16 bits.* The count of rules in the cache's header and a rule's place in the order (`nextRuleOrder_`) end
  at 65,535, and `KEPT_ORDERS` (4,096) counts on the 1,500. Widen them, or keep a limit there and say on screen when it
  cuts.

Changes `CSS_CACHE_VERSION`: each book is laid out again once.
