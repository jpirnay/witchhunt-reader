# Thirteen jumps in the reader, each with its own steps

Part of [Code quality clean-up](../code-quality-clean-up.md). Planned for: after 2.60, not picked yet.

**Open.** Thirteen places in the reader jump to a position (percent, printed page, star, bookmark, link, search hit,
chapter). Each writes out the same steps: take the render lock, set the chapter, set the target, drop the chapter on
screen, ask for a clean refresh. Some leave a step out.

**Why it matters.** Two faults come from it, and both go away with it:
- **A link or a jump can lead to the wrong chapter.** Links, jumps by percent and by printed page read `book.bin`
  without the render lock while the status bar may read it too. Low: it takes both at the same moment, such as a tap on
  a link right after a page turn.
- **Traces of the page before after some jumps.** Percent, printed page, star and search hit do not ask for the clean
  refresh that a chapter jump gets. Every such jump; how strong it is was not measured.

**Where.** `navigateToHref()`, `jumpToPercent()`, `resolvePercent()`, `onReaderMenuConfirm()`, `showSearchHit()`,
`applyPendingBookmarkJump()` and others in `EpubReaderActivity.cpp`; `ReaderUtils::enforceExitFullRefresh()` is the step
for the refresh.

**Size and risk.** About 120 lines less. Medium risk: the central path of the reader.

**When.** After [The page prepared ahead is cleared by hand in ten
places](the-page-prepared-ahead-is-cleared-by-hand-in-ten-places.md), and after the rule on the render lock is written
down at the class.

**Next step.** One `goTo()` that takes the chapter, the target and what differs (does it count as a place asked for, is
the place before remembered), and does everything under the lock. How each target is found stays where it is. If this
has to wait, the two faults can be mended at their places.
