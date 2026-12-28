# Covers are found and judged in many ways

Part of [Code quality clean-up](../code-quality-clean-up.md). Planned for: 2.61 for the faults named here; the
clean-up itself after 2.60, not picked yet.

**Open.** Which picture is a book's cover, whether the copy on the card is good and whether a thumbnail is complete are
decided in several places each: four functions ask about `cover.img`, five decide whether a BMP is whole, two keep a
list of file names of their own beside `SidecarFiles::coverPath()`, and `ensureCoverThumb()` stands twice.

**Why it matters.** Five faults came from it. Two are mended for 2.60, three are open and go away with it:
- **A cover replaced with a card reader keeps its old thumbnail** on Home and in the Library. Only Book Info looks at
  the file's date. Always in that case; uploads over Wi-Fi and USB are right.
- **A `.bmp` cover beside an EPUB gives no sleep cover.** When it is removed later, the book has no cover on Home
  either. Rare.
- **A GIF cover is tried again at each visit** until the number of tries is used up, because it goes to the converter
  for PNG. Rare.

**Where.** `generateThumbAt()`, `beginThumbSession()`, `coverImageComplete()`, `ensureCoverImageCached()` in
`lib/Epub/Epub.cpp`; `isCoverThumbComplete()` and `ensureCoverThumb()` in `ReaderActivity.cpp`; `CoverThumbLoader`;
`Txt.cpp`.

**Size and risk.** About 300 lines less, in two or three PRs. Medium risk. No change to a decoder.

**When.** After the 2.60 changes to the covers are merged.

**Next step.** One function that opens a cover's source and says what it is, one state for `cover.img`, one test for a
whole BMP. Ask for the newer file once for each cover that is shown (one look at the card's folder), or correct
`docs/sidecar-files.md` if that costs too much. See also [Library](../library.md).
