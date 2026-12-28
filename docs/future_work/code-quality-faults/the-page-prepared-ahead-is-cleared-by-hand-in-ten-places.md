# The page prepared ahead is cleared by hand in ten places

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: after 2.60, the first of
three.

**Open.** The cause of a fault, not only untidy code. What the reader knows about the page it has drawn ahead stands in
five fields. Ten places clear them, each its own part. One part left standing let two quick page turns show the wrong
page, or restart the reader at the end of a chapter. #1450 mends that case with a check where the page is shown; the ten
places are as they were. Found by reading the code (2026-12-27); not seen on a reader.

**Why it matters.** The next change to page turns can bring such a fault back. The same pattern stands three more times:
the state of the page shown while a chapter is laid out (nine places), the marks of the bars and notes over the page
(four places), and the question whether to draw ahead (six places, six conditions).

**Where.** `dropStagedPageWork()` clears all of it; `pageTurn()`, `jumpPages()`, `stopAutomaticPageTurn()` and others do
it by hand. Then `renderSectionBuildingPass()`, `openReaderBars()`, `dismissLiveBars()`, `mayArmPreRender()`, all in
`EpubReaderActivity.cpp`.

**Size and risk.** About 160 lines less, in four PRs. Medium risk: the path of every page turn, so each PR needs a run
on a reader.

**Next step.** Put `usePreRenderedBuffer` and its neighbours into `PreRenderedPage` as one state (none, ready, handed
over), and clear it in one function only. Then the same for the other three, one PR each. [Reader priority
scheme](../reader-priority-scheme.md) works on the same code.
