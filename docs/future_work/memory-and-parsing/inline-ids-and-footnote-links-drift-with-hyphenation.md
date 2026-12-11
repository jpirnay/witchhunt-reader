# Inline ids and footnote links drift with hyphenation

Part of [Memory and parsing](../memory-and-parsing.md).

**Fixed in the layout (#1009, for #1006); the test still allows the drift.** A word that hyphenation splits was one
token to the parser and two in the lines, so the lines' count ran ahead and an inline id (#846) or a footnote link
could be recorded on the page before its word's. `TokenBoundary::Boundary` now carries `splitPart`
(`TokenBoundary.h`), set on a hyphenation remainder (`ParsedText::hyphenateWordAtIndex`) and on a Bionic Reading
span after the first, and `TokenBoundary::parserTokens()` counts such a boundary as no token.
`SECTION_FILE_VERSION` went to 134 with it.

**Open.** `AnchorMap.InlineIdsHoldWithHyphenationOn` (`test/epub_pipeline/AnchorMapTest.cpp`) still passes with an id
one page off (`maxPagesOff <= 1`, the link Back stack's tolerance, `EpubLinkBackStack::returnDepth`), and its comment
still describes the drift and links this file.

**Next step.** Run the test, tighten it to the word's page (0 of 40 ids off, as
`InlineIdsNameTheirWordsPageWithHyphenationOff` asserts), correct its comment, and delete this file.

**The measurement the test holds.** `test_inline_anchors.epub`, chapter 4: an id before every fourth marker word of a
paragraph of long words, 40 ids, 8 to a 96-token window, under the queue's 16. Before the fix, with hyphenation on, 84
words split and 2 of 40 ids named the page before their word's, none a later one or further. Past the 16 ids the
queue holds per window, ids are recorded at the page reached so far: a first measure with an id before every third
token (56 of 159 off) showed that cap, not hyphenation.

Also approximate, recorded only: an id between the images of an image-only paragraph whose images cross pages
(`<p><img/><a id/><img/><img/></p>`) names the last image's page, not the next image's:
`ChapterHtmlSlimParser::placeImageOnlyParagraph` records the waiting ids once all its images are placed
(`flushAnchorsInRange`). The one case now recorded late (master before #846 put it later still, at the next block's
lines); recording per placed image would be exact, worth it only if a book shows it.
