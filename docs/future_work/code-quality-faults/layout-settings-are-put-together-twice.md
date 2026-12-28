# Layout settings are put together twice

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: after 2.60, the second of
three.

**Open.** The cause of a fault, not only untidy code. The reader and the sleep screen each fill in the settings of a
chapter's layout (`Section::BuildParams`) by hand. The sleep screen's list lacked the text's measured size, so the page
under the sleep picture was laid out again in another size. #1450 adds that value; there are still two lists. Found by
reading the code (2026-12-27); not seen on a reader.

**Why it matters.** The next new layout setting can be forgotten in one of them the same way. Also, some of the values
the reader uses are kept in the statistics of the last drawing (`lastRenderStats`), where nobody expects them.

**Where.** `makeSectionBuildParams()` and `drawCurrentPageToBuffer()` in `EpubReaderActivity.cpp`.

**Size and risk.** About 60 lines. Low risk.

**Next step.** One function for both, from the book's settings, the page's size and the measured text size. Take the
layout's values out of the statistics.
