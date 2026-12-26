# A long stylesheet is skipped at 24 KB plus its size

Part of [Memory and parsing](../memory-and-parsing.md).

**Open.** `Epub::parseCssFiles` compiles a stylesheet only with 24 KB and the file's size free
(`CSS_PARSE_BASE_HEAP_BYTES + cssFileSize`). An X3 has about 65 KB free at that point of a first open, so a file of
about 40 KB or more is skipped, and the book opens without its styles at every open. The size stood for the selectors
the compile held in a map. Since #1324 it holds 20 bytes a rule, whatever the names are (`CssParser::stagedRules_`),
and asks the heap itself before each block it takes.

**Why it matters.** Such a book has none of its styles on the X3 and the X4, and is fine on the boards with PSRAM.

**Where.** The gate in `Epub::parseCssFiles` (`lib/Epub/Epub.cpp`); what the compile leaves free
(`CSS_COMPILE_HEAP_LEFT`, `CssParser.cpp`).

**Next step.** On the host 1,500 rules, the most a book can have, leave 29 KB of 64.9 KB (`CssCompileHeapTest`), which
does not count the read from the book (its inflate ring takes up to 32 KB while the file is copied out). Measure first
opens on an X3 with files of 40 to 128 KB, on a fresh heap and on a worn one, then set the gate from the rules the file
can hold, at most `MAX_RULES`, instead of from its size.
