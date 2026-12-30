# Book Info shows less than a minute as 0m

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: 2.61.

**Open.** Book Info shows a reading time under a minute as `0m`. The other screens show its seconds. Found by reading
the code (2026-12-27); not seen on a reader.

**Why it matters.** Seen only in a book that was just begun.

**Where.** The local time format in `src/activities/home/BookInfoActivity.cpp`.

**Next step.** Use the function the other screens share.
