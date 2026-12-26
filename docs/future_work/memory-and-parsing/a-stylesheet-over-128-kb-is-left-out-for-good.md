# A stylesheet over 128 KB is left out for good

Part of [Memory and parsing](../memory-and-parsing.md).

**Open.** `Epub::parseCssFiles` leaves out a stylesheet longer than 128 KB (`MAX_CSS_FILE_SIZE`), on every board, and
saves the rules cache without it. Only the log says so.

**Why it matters.** A book whose own stylesheet is that long has none of its styles. No such book has been reported. The
limit came with crosspoint-reader PR #952, for a book that carries its publisher's home page stylesheet of 250 KB, which
no chapter needs.

**Where.** `Epub::parseCssFiles` (`lib/Epub/Epub.cpp`); the 1,500 rules a book has room for (`CssParser::MAX_RULES`).

**Next step.** Memory is no reason for it any more: a compile holds 20 bytes a rule, whatever the file's length. But the
1,500 rules are shared by all stylesheets of a book, so a long one no chapter needs would take the place of the book's
own. Read such a file last, or only if a chapter links it, and measure on an X3 how long a first open then takes. A
cache saved without the file stays as it is until `CSS_CACHE_VERSION` is raised.
