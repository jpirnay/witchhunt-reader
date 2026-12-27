# The log line of a drop cap prints nonsense

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: after 2.60, not picked yet.

**Open.** The debug line for a drop cap passes a `TextScale` object to `%.2f`. It and the numbers after it are garbage.
Nothing on the screen. Found by reading the code (2026-12-27); not seen on a reader.

**Why it matters.** Only for those who read the log of a development build.

**Where.** `ChapterHtmlSlimParser::finalizePendingDropCap()`; `logPrintf()` in `lib/Logging/Logging.h`.

**Next step.** Print `raw()`. Then give `logPrintf()` the compiler's format check, which finds the others of this kind.
Expect some work with `%u` and `uint32_t`.
