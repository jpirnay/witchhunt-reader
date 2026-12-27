# A failed web page install counts as complete

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: after 2.60, not picked yet.

**Open.** When the web interface's pages are unpacked onto the card, a failed `close()` is not noticed, neither of a
page nor of the mark that says the pages are complete. Found by reading the code (2026-12-27); not seen on a reader.

**Why it matters.** Low: it takes a card error at that moment. A page can then be cut off, and the reader does not
install it again.

**Where.** `unpack()` in `src/network/WebAssets.cpp`.

**Next step.** Check both, and write no mark when a page failed. Every other writer does so.
