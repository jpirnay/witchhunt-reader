# Long functions in the chapter parser

Part of [Code quality clean-up](../code-quality-clean-up.md). Planned for: after 2.60, not picked yet.

**Open.** `ChapterHtmlSlimParser::startElement()` has 1,434 lines, the class 249 members, and a block of text is ended
in about fifteen ways.

**Why it matters.** Every new feature of the layout is one more branch there.

**Where.** `lib/Epub/Epub/parsers/ChapterHtmlSlimParser.cpp`; `ParsedText.cpp`, which keeps five lists of words in step
at a dozen places.

**Size and risk.** Many PRs that only move code. Medium risk: the hottest code of a first open.

**Next step.** First the size of a picture as a function of its own with host tests, then one family of tags a PR
(pictures, tables, links). One way to end a block. The marks of places (page numbers, anchors) as a class. Read the
stack frames before and after: the functions have to stay out of line, and the deepest point must not grow. Compare the
pipeline's goldens and the layout time on the X3. See also [Parser state most books never
use](../memory-and-parsing/parser-state-most-books-never-use-is-held-by-every-build.md).
