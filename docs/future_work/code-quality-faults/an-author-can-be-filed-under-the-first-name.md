# An author can be filed under the first name

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: after 2.60, not picked yet.

**Open.** When the blank in an author's name is a no-break space, the Library does not see it as a blank and files the
author under the first name. Found by reading the code (2026-12-27); not seen on a reader.

**Why it matters.** Rare: it takes such a space in the book's own data.

**Where.** `isSpace()` and `tidySpaces()` in the Library's `LibraryKeys.cpp`: the second knows the no-break space, the
first does not.

**Next step.** One rule for both, with a test. The stored keys change, so it needs a new version of the library index:
do it with the next change that raises it.
