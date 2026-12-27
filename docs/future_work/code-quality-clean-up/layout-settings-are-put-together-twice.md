# Layout settings are put together twice

Part of [Code quality clean-up](../code-quality-clean-up.md). Planned for: after 2.60, not picked yet.

**Open.** The reader and the sleep screen each fill in the settings of a chapter's layout (`Section::BuildParams`) by
hand. Some of the values the reader uses are kept in the statistics of the last drawing (`lastRenderStats`).

**Why it matters.** The sleep screen's list lacked the text's measured size, so the page under the sleep picture was
laid out again in another size. #1450 adds the value; the next new setting can be forgotten the same way.

**Where.** `makeSectionBuildParams()` and `drawCurrentPageToBuffer()` in `EpubReaderActivity.cpp`.

**Size and risk.** About 60 lines. Low risk.

**Next step.** One function for both, from the book's settings, the page's size and the measured text size. Take the
layout's values out of the statistics.
