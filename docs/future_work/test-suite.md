# Host test suite

Status: open items from the second test-suite audit (#547). The audit removed about 270 redundant test
cases; the items below are coverage it found missing, tests to strengthen, rename or move, and small code
cleanups it noticed. Of the suites added since, `ImageFileFaultTest` covers part of the GIF item; none closes one.

## Firmware paths with no host test

- `ListController::tapVertical` (`src/activities/ListController.cpp`): single Up/Down step,
  double-tap paging, the `completesDoubleTap` hand-off and the fitsOnePage double step. It is the
  only path for non-long Up/Down and has had no host test since 2e395e8e7. Next step: a
  ListController test that drives it with synthetic taps.
- `recordCarouselCoverTargets()` (`LyraCarouselTheme.cpp`): centre-first record order, clamp, and
  skipping absent slots, via `TapTargets::homeCovers()`. The layout tests only cover `compute()` and
  `clampToScreen()`. Next step: make it callable without the theme or renderer, then test it.
- `GifToFramebufferConverter::decodeToFramebuffer`: row mapping, scaling (the interlaced branch too) and the
  cache's contents (f9885e4a3 fixed a real bug here). `ImageFileFaultTest` now drives the real entry point through a
  renderer stub, for malformed files, a failed card read and a one-pixel decode that writes its cache. The GIF decode
  tests (`GifDecode`, `GifDecodeStress`) use the test-only `decodeFirstFrameToGrayscale`.
  Next step: the same stub with a picture whose rows and scale can be checked.
- `ListRowTap::apply(..., std::atomic<int>&)`: the overload is untested, though `UiListActivity`,
  `TabbedUiListActivity` and `FileBrowserActivity` call it. Next step: a test beside the existing
  `ListRowTap` cases.
- `ReaderUtils::isTouchMenuTap` / `detectTouchPageTurn`: they call `TapZones::zoneFor`, but the
  header needs `GfxRenderer` and `MappedInputManager` and has no host test. Next step: a fake-input
  test that pins the page-turn mapping (prev/next, inverted tap, y bounds).
- `ReleaseJsonParser::setFirmwareAssetName` (tests/OTA): no test calls it. Every board but the X3/X4
  updates from `firmware-<board>.bin`, the name taken from the build's board tag (`OtaUpdater`); only
  the default `firmware.bin` is exercised. `ReleaseJsonParserTest` already has a `firmware-x4pro.bin`
  asset among its fixtures but never selects it. Next step: one case per board asset name.
- `HttpRange`: no test states why the budget is record block plus Wi-Fi margin, except through the
  ladder values. If the margin is retuned, add a measured-value table test.

## Tests that cannot see a corruption

- `zip_entry_reader` and `CssParserTest` compare inflated bytes only against the other inflate path,
  or not at all (`zip_entry_reader`'s `LoggingStub.cpp` stubs `uzlib_crc32` to return its input). With
  the memcpy LZ copy's source offset corrupted they still pass. Next step: a known-content oracle
  (CRC-32 or a hash of a deflated fixture entry).
- `tinflate.c` is still built with `UZLIB_CONF_USE_MEMCPY=0` by `epub_pipeline` (EpubPipelineTest,
  the dump tools) and by `font_group_stream`'s `uzlib_font_ring` and its dependents
  (`font_cache_manager`, `fallback_face_provider`, `flash_lang_partition`, `ui_font_compression`).
  Next step: `target_compile_definitions(... UZLIB_CONF_USE_MEMCPY=1)` on them. The ring path does
  not use the memcpy copy, so the font targets gain nothing; the pipeline targets do.

## Goldens and fixtures to extend so that unit tests can go

- A `<pre>` styled by its own rule with an inline `<span>` inside is not in
  `test_block_emphasis.epub`; only `BlockEmphasisFixture.BlockquoteAndPreReachTheirChildren` covers
  it. Next step: add it as a chapter, regenerate the golden, delete that test.
- No golden reaches the widow on the last page of a paragraph longer than a page
  (`ChapterHtmlSlimParser::keepTogetherBreak`'s "further on" branch on a continuation page, whole or
  laid out in parts). `test_keep_together.epub`'s long chapter ends with 26 lines on its last page.
  Next step: size it so the last page would take one line, then delete the Heap cases of
  `KeepTogetherFixture.ParagraphLongerThanAPageStillSplits` and
  `ParagraphLaidOutInPartsKeepsItsLastLines`.
- `CssCascade`: a resolve-level test that `h1 + p` does not style `p` would replace the
  accessor-based unsupported-selector checks (`CssCascade.SiblingAndOverlongChainsStayUnsupported`
  counts `unsupportedSelectors()`).

## Renames, moves and folds

- `test/epub_pipeline/SidecarFilesTest.cpp` (15 cases) compiles no EPUB code, only
  `lib/FsHelpers/SidecarFiles`. Move it to `test/sidecar_files`, beside that directory's 11 cases.
- `BookMetadataCacheTest.AnInOrderTocReadsTheSpineAboutOnceWithoutTheIndex` is named after a
  per-spine index that no longer exists. Rename it, e.g. `AnInOrderTocReadsTheSpineAboutOnce`.
- `test/epub_benchmark`'s suite name `ExpatBaseline` (its four cases in `EpubParserBenchmark.cpp`) and
  its comments name expat, which `SaxParser` replaced. Rename. (It is a hand-run tool since #643.)
- Optional: fold the 36 `css_gaps` tests into `epub_css/CssParserTest.cpp` and drop the binary and its
  `LoggingStub`. The case count does not change.

## Small code cleanups

- CRC-32 is written twice, the same bit-by-bit loop: `FsHelpers::crc32` (`lib/FsHelpers/Crc32.h`, which
  the slot files `ReadingStatsSlotFile` and `RecentBooksFile` share and `Bitmap.cpp` uses) and
  `serialtransfer::crc32Update` (`SerialTransferProtocol.cpp`, which `CjkUiFonts.cpp` and
  `SerialTestApiFiles.cpp` borrow). Each has its own check-value test (`SlotFileCrc`, `SerialTransferCrc`).
  Next step: keep `FsHelpers::crc32`, point the serial callers at it, and keep one check-value test.
  `FlashLangPartition.cpp`, `LangPack.cpp` and `HyphenationStore.cpp` wrap the ROM's `esp_rom_crc32_le`,
  which costs no flash; they stay.
- `FirmwareBoardTag.MagicFirstCharIsUnique` checks the test's own copy of the magic. Make it a
  `static_assert` next to `MAGIC_LEN` in `FirmwareBoardTag.cpp` and drop the test.
- Four tests replace the global `operator new`/`operator delete` with `malloc`/`free` to count allocations, and
  GCC on CI's Linux warns `-Wmismatched-new-delete` at their sized `operator delete`: `BookmarksTest.cpp:32`,
  `CjkLineBreakTest.cpp:164`, `HtmlToPlainTextTest.cpp:25`, `InlineListFunctionRefTest.cpp:30`. Harmless, but
  it buries new warnings in the unit-test log. Next step: try `noinline` on the replacements, else turn the
  warning off for those four targets, and check the CI log is clean. Seven more suites replace them through
  helpers of their own (`vertical_text`, `ttf_font`, `cjk_layout`, `book_metadata_cache`,
  `file_browser_model`, `hal_storage`, `ot_shaper_port`); whether they warn too is not checked.

## epub_optimizer sweep

The real-book sweep (`test/web/epub_optimizer_test.mjs`) runs every EPUB in `test/epubs` and
`test/fixtures`, 70 books now. When it ran 46, 44 of them printed "nothing split". Trim it to the
structurally distinct books: anchors, TOC edges, footnotes, images, CJK and moby-dick.

## Tests that fail or crawl on Windows only

CI runs on Linux and passes. On the Windows PC, 2026-12-26:

- 17 tests of `epub_pipeline` fail with or without a change. 16 delete their temporary folder with a throwing
  `fs::remove_all` while a file in it is open (`TableCellTextHeap`, `TableCellLines` and others); one in
  `OwnedBuildRegionTest` looks for `/spines/` in a path with backslashes. A real failure would hide among them. Next
  step: close the section and the book first, use the overload with `std::error_code`, and `generic_string()`.
- 3 of the 6 tests of `EpubProtectedPipelineTest` fail; the cause was not looked for.
- `BookBinIntegrityTest.OneCutShortAnywhereIsNotLoaded` took 183 of the 199 s of its suite on a busy PC. Next step: see
  how long it takes in CI. If it is slow there, cut at the records' borders and at a sample of places between them.
- `epub_pipeline_dump` cannot open a book whose file name is not ASCII: it prints no pages and no error. Next step: a
  main function with wide characters, or an error message.
