# Long functions in the reader's screen

Part of [Code quality clean-up](../code-quality-clean-up.md). Planned for: after 2.60, not picked yet.

**Open.** `EpubReaderActivity.cpp` has 11,048 lines and its class 196 members. `renderContents()` has 695 lines,
`buildSection()` 635, `stepBackgroundSectionBuild()` 459.

**Why it matters.** Most faults of the reader's screen found in this review sit here.

**Where.** `src/activities/reader/EpubReaderActivity.cpp`.

**Size and risk.** Many PRs that only move code. Medium risk.

**When.** After [the page prepared
ahead](../code-quality-faults/the-page-prepared-ahead-is-cleared-by-hand-in-ten-places.md) and [the
jumps](../code-quality-faults/some-jumps-lead-to-the-wrong-chapter-or-leave-traces.md) have one place each. Cutting
earlier would spread the scattered state over more files.

**Next step.** First give each of these one owner: the frame buffer that is lent to a build (written out at eight
places), the pair of chapter and page (eleven pairs compared by hand), and the choice of the refresh (four places). Then
cut the long functions, and last the file, as [Reader
architecture](../reader-architecture.md#split-epubreaderactivitycpp) proposes.
