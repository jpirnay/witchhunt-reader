# Some jumps lead to the wrong chapter or leave traces of the old page

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: after 2.60, the third of
three.

**Open.** Two faults with one cause:
- **A link or a jump can lead to the wrong chapter.** Links, jumps by percent and by printed page read `book.bin`
  without the render lock while the status bar may read it too. Rare: it takes both at the same moment, such as a tap on
  a link right after a page turn.
- **Traces of the page before can stay after some jumps.** Percent, printed page, star and search hit do not ask for the
  clean refresh that a chapter jump gets. Every such jump; how strong it is was not measured.

The cause: thirteen places in the reader jump to a position, and each writes out the same steps by itself: take the
render lock, set the chapter, set the target, drop the chapter on screen, ask for a clean refresh. Some leave a step
out. Found by reading the code (2026-12-27); not seen on a reader.

**Why it matters.** Mending the two at their places leaves thirteen lists of steps, and a new kind of jump adds one.

**Where.** `navigateToHref()`, `jumpToPercent()`, `resolvePercent()`, `onReaderMenuConfirm()`, `showSearchHit()`,
`applyPendingBookmarkJump()` and others in `EpubReaderActivity.cpp`; `ReaderUtils::enforceExitFullRefresh()` is the step
for the refresh.

**Size and risk.** About 120 lines less. Medium risk: the central path of the reader, so it needs a run on a reader.

**When.** After [The page prepared ahead is cleared by hand in ten
places](the-page-prepared-ahead-is-cleared-by-hand-in-ten-places.md), and after the rule on the render lock is written
down at the class.

**Next step.** One `goTo()` that takes the chapter, the target and what differs (does it count as a place asked for, is
the place before remembered), and does everything under the lock. How each target is found stays where it is. If this
has to wait, the two faults can be mended at their places.
