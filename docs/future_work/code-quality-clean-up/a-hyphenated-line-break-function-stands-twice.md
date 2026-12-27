# A hyphenated line break function stands twice

Part of [Code quality clean-up](../code-quality-clean-up.md). Planned for: after 2.60, not picked yet.

**Open.** `computeHyphenatedLineBreaksFromIndex()` is `computeHyphenatedLineBreaks()` started at a later word. The one
difference, the first line's indent, cannot occur there.

**Why it matters.** A change to the breaking of lines has to be made twice.

**Where.** `lib/Epub/Epub/ParsedText.cpp`.

**Size and risk.** About 95 lines less. Low risk: the pipeline's goldens cover it.

**Next step.** Give the first function a start, and delete the second. Layout time on the X3 must not grow.
