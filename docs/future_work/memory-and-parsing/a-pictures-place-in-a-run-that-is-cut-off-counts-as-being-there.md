# A picture's place in a run that is cut off counts as being there

Part of [Memory and parsing](../memory-and-parsing.md). Planned for: 2.61.

**Open.** Found by reading the code (2026-12-27, R290); no book has shown it. A chapter cut short for want of memory is
shown before its second layout where the file has the page the reader comes for (`EpubNavigationTarget::isIn()`). A place
on one of several picture pages that follow each other is the picture's number in the run and the run's length, and
`placeIn()` scales the number where another layout has a longer or shorter run. In a file that ends inside the run it is
only shorter because it was cut. Picture 3 of 5, with two of them in the file, comes out as the run's first page, and
`isIn()` takes that for the page.

**Why it matters.** The reader opens the book on the first picture of the run, not on the one it was closed on. The next
turn goes on from there. It takes a place that was saved in another layout, in a chapter that was cut in a run of
pictures since. No place is lost, and the second layout has the right page.

**A second one on the same page.** Next Section goes by the entry the page on screen is in. On the last page of a cut file
that can be an entry that was read and whose text is not there (its id has the last page). The press then goes to the
entry after it.

**Where.** `EpubNavigationTarget::isIn()` and `placeIn()`; `picturePageOf()` has the same rule for a place that is
saved. `ChapterJump::entryAt()` and `toNeighbour()`.

**Next step.** In `isIn()`, for a place with a picture's number, ask also that the page of the text behind the run comes
before the last one.
