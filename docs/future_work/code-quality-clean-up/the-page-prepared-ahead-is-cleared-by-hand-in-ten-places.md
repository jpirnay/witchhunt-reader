# The page prepared ahead is cleared by hand in ten places

Part of [Code quality clean-up](../code-quality-clean-up.md). Planned for: after 2.60, not picked yet.

**Open.** What the reader knows about the page it has drawn ahead stands in five fields. Ten places clear them, each its
own part. The same pattern again: the state of the page shown while a chapter is laid out (nine places), the marks of
the bars and notes over the page (four places), and the question whether to draw ahead (six places, six conditions).

**Why it matters.** One field left out gave the fault with two quick page turns that #1450 mends. The next field will do
the same.

**Where.** `dropStagedPageWork()` is the function for the first; `pageTurn()`, `jumpPages()`, `stopAutomaticPageTurn()`
and others do it by hand. Then `renderSectionBuildingPass()`, `openReaderBars()`, `dismissLiveBars()`,
`mayArmPreRender()`, all in `EpubReaderActivity.cpp`.

**Size and risk.** About 160 lines less, in four PRs. Medium risk.

**When.** First of the changes to the reader's screen.

**Next step.** Put `usePreRenderedBuffer` and its neighbours into `PreRenderedPage` as one state (none, ready, handed
over), and clear it in one function only. Then the same for the other three, one PR each. [Reader priority
scheme](../reader-priority-scheme.md) works on the same code.
