# Full-pipeline equivalence harness:
# builds the REAL Epub/Section/ParsedText/CssParser pipeline for the host against
# deterministic stubs (GfxRenderer metrics, ESP heap/wdt, I18n) and the real-I/O
# HalStorage shim from test/zip_entry_reader.
enable_language(C)

set(PIPELINE_SOURCES
  PipelineRunner.cpp
  LoggingImpl.cpp
  BookProtectionStub.cpp
  # lib/Epub — the code under test
  ${REPO_ROOT}/lib/Epub/Epub.cpp
  ${REPO_ROOT}/lib/Epub/Epub/Section.cpp
  ${REPO_ROOT}/lib/Epub/Epub/SpinePageIndex.cpp
  ${REPO_ROOT}/lib/Epub/Epub/HeadingCarry.cpp
  ${REPO_ROOT}/lib/Epub/Epub/Page.cpp
  ${REPO_ROOT}/lib/Epub/Epub/TableColumns.cpp
  ${REPO_ROOT}/lib/Epub/Epub/PagePreview.cpp
  ${REPO_ROOT}/lib/Epub/Epub/CjkLineBreak.cpp
  ${REPO_ROOT}/lib/Epub/Epub/CjkPunctuation.cpp
  ${REPO_ROOT}/lib/Epub/Epub/ParsedText.cpp
  ${REPO_ROOT}/lib/Epub/Epub/BackupFont.cpp
  ${REPO_ROOT}/lib/EpdFont/GlyphFallback.cpp
  ${REPO_ROOT}/lib/Epub/Epub/TypographyProfile.cpp
  ${REPO_ROOT}/lib/Epub/Epub/BookMetadataCache.cpp
  ${REPO_ROOT}/lib/Epub/Epub/TxtRange.cpp
  ${REPO_ROOT}/lib/Epub/Epub/TextBook.cpp
  ${REPO_ROOT}/lib/Epub/Epub/TextFormat.cpp
  ${REPO_ROOT}/lib/Epub/Epub/BodySize.cpp
  ${REPO_ROOT}/lib/Epub/Epub/MetadataSidecar.cpp
  ${REPO_ROOT}/lib/Epub/Epub/FootnotePreviews.cpp
  ${REPO_ROOT}/lib/Epub/Epub/FootnoteShape.cpp
  ${REPO_ROOT}/lib/Epub/Epub/EpubImageManifest.cpp
  ${REPO_ROOT}/lib/Epub/Epub/BookSearch.cpp
  ${REPO_ROOT}/lib/Epub/Epub/BookSearchHitFile.cpp
  ${REPO_ROOT}/lib/Epub/Epub/css/CssParser.cpp
  ${REPO_ROOT}/lib/Epub/Epub/parsers/ChapterHtmlSlimParser.cpp
  ${REPO_ROOT}/lib/Epub/Epub/parsers/ChapterPageList.cpp
  ${REPO_ROOT}/lib/Epub/Epub/parsers/ContainerParser.cpp
  ${REPO_ROOT}/lib/Epub/Epub/parsers/ContentOpfParser.cpp
  ${REPO_ROOT}/lib/Epub/Epub/parsers/DescriptionText.cpp
  ${REPO_ROOT}/lib/Epub/Epub/parsers/PageListSink.cpp
  ${REPO_ROOT}/lib/Epub/Epub/parsers/PageMapParser.cpp
  ${REPO_ROOT}/lib/Epub/Epub/parsers/TocNavParser.cpp
  ${REPO_ROOT}/lib/Epub/Epub/parsers/TocNcxParser.cpp
  ${REPO_ROOT}/lib/Epub/Epub/blocks/TextBlock.cpp
  ${REPO_ROOT}/lib/Epub/Epub/VerticalDraw.cpp
  ${REPO_ROOT}/lib/Epub/Epub/VerticalOrientation.cpp
  ${REPO_ROOT}/lib/Epub/Epub/FlowContext.cpp
  ${REPO_ROOT}/lib/Epub/Epub/blocks/ImageBlock.cpp
  ${REPO_ROOT}/lib/Epub/Epub/hyphenation/HyphenationCommon.cpp
  ${REPO_ROOT}/lib/Epub/Epub/hyphenation/Hyphenator.cpp
  ${REPO_ROOT}/lib/Epub/Epub/hyphenation/LanguageRegistry.cpp
  ${REPO_ROOT}/lib/Epub/Epub/hyphenation/LiangHyphenation.cpp
  ${REPO_ROOT}/lib/Epub/Epub/converters/GifToFramebufferConverter.cpp
  ${REPO_ROOT}/lib/Epub/Epub/converters/ImageDecoderFactory.cpp
  ${REPO_ROOT}/lib/Epub/Epub/converters/ImageToFramebufferDecoder.cpp
  ${REPO_ROOT}/lib/Epub/Epub/converters/JpegToFramebufferConverter.cpp
  ${REPO_ROOT}/lib/Epub/Epub/converters/PngToFramebufferConverter.cpp
  # supporting libs the pipeline links against
  ${REPO_ROOT}/lib/Md/MdHtmlWriter.cpp
  ${REPO_ROOT}/lib/Md/MdInline.cpp
  ${REPO_ROOT}/lib/Md/MdLine.cpp
  ${REPO_ROOT}/lib/Md/MdScan.cpp
  ${REPO_ROOT}/lib/Txt/HtmlOut.cpp
  ${REPO_ROOT}/lib/Txt/ScriptCount.cpp
  ${REPO_ROOT}/lib/Txt/TxtHeading.cpp
  ${REPO_ROOT}/lib/Txt/TxtScan.cpp
  ${REPO_ROOT}/lib/Txt/TxtToHtml.cpp
  ${REPO_ROOT}/lib/ZipFile/ZipFile.cpp
  ${REPO_ROOT}/lib/InflateReader/InflateReader.cpp
  ${REPO_ROOT}/lib/uzlib/src/tinflate.c
  ${REPO_ROOT}/lib/FsHelpers/BookCache.cpp
  ${REPO_ROOT}/lib/FsHelpers/FsHelpers.cpp
  ${REPO_ROOT}/lib/FsHelpers/FileReplace.cpp
  ${REPO_ROOT}/lib/FsHelpers/RecordFile.cpp
  ${REPO_ROOT}/lib/FsHelpers/SidecarFiles.cpp
  ${REPO_ROOT}/lib/CooperativeAbort/CooperativeAbort.cpp
  ${REPO_ROOT}/lib/Utf8/Utf8.cpp
  ${REPO_ROOT}/lib/GfxRenderer/Bitmap.cpp
  ${REPO_ROOT}/lib/GfxRenderer/BitmapRowCache.cpp
  ${REPO_ROOT}/lib/GfxRenderer/BitmapHelpers.cpp
  ${REPO_ROOT}/lib/ImageToBmp/ImageToBmp.cpp
  ${REPO_ROOT}/lib/JpegToBmpConverter/JpegToBmpConverter.cpp
  ${REPO_ROOT}/lib/ProgressiveJpeg/ProgressiveJpeg.cpp
  ${REPO_ROOT}/lib/PngToBmpConverter/PngToBmpConverter.cpp
  ${REPO_ROOT}/lib/PngDecoder/PngStreamDecoder.cpp
  ${REPO_ROOT}/lib/TJpgDec/src/tjpgd.c
  # ParsedText's bidi line pass
  ${BIDI_LAYOUT_SOURCES}
)

set(PIPELINE_INCLUDES
  # Our stubs must shadow the real device headers: GfxRenderer.h, HalDisplay.h,
  # I18n.h, esp_*.h.
  ${CMAKE_CURRENT_SOURCE_DIR}
  # Real stdio-backed FsFile/Storage (shadows test/shims/HalStorage.h).
  ${REPO_ROOT}/test/zip_entry_reader
  # Arduino shims: Arduino.h, Print.h, HardwareSerial.h, WString.h.
  ${REPO_ROOT}/test/shims
  ${REPO_ROOT}
  ${REPO_ROOT}/lib
  ${REPO_ROOT}/lib/Epub
  ${REPO_ROOT}/lib/EpdFont
  # For Bitmap.h/BitmapHelpers.h only — our stub dir precedes this, so the
  # real GfxRenderer.h in the same directory stays shadowed.
  ${REPO_ROOT}/lib/GfxRenderer
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/lib/Md
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/lib/Serialization
  ${REPO_ROOT}/lib/Txt
  ${REPO_ROOT}/lib/Utf8
  ${REPO_ROOT}/lib/ZipFile
  ${REPO_ROOT}/lib/BookProtection  # BookSession.h, ProtectionManifest.h: BookProtectionStub.cpp
  ${REPO_ROOT}/lib/InflateReader
  ${REPO_ROOT}/lib/uzlib/src
  ${REPO_ROOT}/lib/FsHelpers
  ${REPO_ROOT}/lib/CooperativeAbort
  ${REPO_ROOT}/lib/ImageToBmp
  ${REPO_ROOT}/lib/JpegToBmpConverter
  ${REPO_ROOT}/lib/PngToBmpConverter
  ${REPO_ROOT}/lib/PngDecoder
  ${REPO_ROOT}/lib/ProgressiveJpeg
  ${REPO_ROOT}/lib/TJpgDec/src
  # FixtureShapingFace.h: the shaping face a Profile may install in the stub renderer's seam
  ${REPO_ROOT}/test/text_shaping
  ${BIDI_LAYOUT_INCLUDES}
)
set_source_files_properties(PipelineRunner.cpp PROPERTIES
  COMPILE_DEFINITIONS SHAPING_FONT_DIR="${REPO_ROOT}/test/fixtures/fonts")

add_executable(EpubPipelineTest
  EpubPipelineTest.cpp
  BookSearchTest.cpp
  BookSearchPageTest.cpp
  CjkRulesTest.cpp
  RubyLayoutTest.cpp
  FingerprintTest.cpp
  LostTocRetryTest.cpp
  TocSourceTest.cpp
  LinkTargetTest.cpp
  BookPathsTest.cpp
  PageListSinkTest.cpp
  PrintedPagesTest.cpp
  MetadataSidecarTest.cpp
  SidecarFilesTest.cpp
  SectionAbortTest.cpp
  SpinePageIndexTest.cpp
  StreamedParseTest.cpp
  FootnotePreviewStoreTest.cpp
  FootnoteResolveSliceTest.cpp
  FootnoteNoteCaptureTest.cpp
  FootnotePageTest.cpp
  ParagraphAnchorTest.cpp
  PageLineCoverTest.cpp
  PageTextLinesTest.cpp
  PagePreviewTest.cpp
  PreviewTurnTest.cpp
  SavedPositionRestoreTest.cpp
  CutChapterRebuildTest.cpp
  KeptReadingStateTest.cpp
  LayoutFingerprintTest.cpp
  StarredPageRelayoutTest.cpp
  PagesWithoutPicturesTest.cpp
  EpubMetadataMemoTest.cpp
  ParsedTextOffsetTest.cpp
  LowHeapLoadTest.cpp
  LongChapterPageTablesTest.cpp
  LongNamesTest.cpp
  EscapedNamesTest.cpp
  TableCellTextHeapTest.cpp
  TableLineSpacingTest.cpp
  TableRowInCellTest.cpp
  LostInChapterTest.cpp
  TableLinksTest.cpp
  LinkNameTest.cpp
  AfterPictureTest.cpp
  LooseTextTest.cpp
  SpaceAroundTest.cpp
  BlockImageHeapTest.cpp
  PageHeapTest.cpp
  StackHeapTest.cpp
  SectionSetupHeapTest.cpp
  SectionTablesTest.cpp
  TableRowFallbackArenaTest.cpp
  AnchorMapTest.cpp
  AnchorPageAccuracyTest.cpp
  TocBoundariesAfterBuildTest.cpp
  TocSharedPageTest.cpp
  SpanAnchorTest.cpp
  ChapterStartTest.cpp
  ImageExtractionTest.cpp
  ImageManifestTest.cpp
  ImageWrapperWidthTest.cpp
  ViewportUnitsTest.cpp
  FloatLinesTest.cpp
  InlineImageTest.cpp
  BookAlignmentLayoutTest.cpp
  HeadingBlockLayoutTest.cpp
  WritingModeLayoutTest.cpp
  LineSpacingLayoutTest.cpp
  ParagraphIndentLayoutTest.cpp
  TxtHtmlTest.cpp
  TxtBookTest.cpp
  MdBookTest.cpp
  ChapterJumpTest.cpp
  ChapterBoundsTest.cpp
  TxtStateMigrationTest.cpp
  BlockEmphasisTest.cpp
  InlineTagStyleTest.cpp
  NoBreakGroupTest.cpp
  ListMarkerTest.cpp
  KeepTogetherTest.cpp
  PageFillTest.cpp
  NativeSizeLayoutTest.cpp
  RootFontSizeTest.cpp
  PrefixedPackageTest.cpp
  BlockElementsTest.cpp
  CapitalTagsTest.cpp
  EntityTest.cpp
  CellAlignmentLayoutTest.cpp
  CellLinesTest.cpp
  DashBreakTest.cpp
  WhiteSpaceLayoutTest.cpp
  CodeStyleLayoutTest.cpp
  TextTransformLayoutTest.cpp
  TextSpacingLayoutTest.cpp
  WideWordLayoutTest.cpp
  InitialLetterLayoutTest.cpp
  LayoutGapsInteractionTest.cpp
  FontFamilyLayoutTest.cpp
  BackupFontPipelineTest.cpp
  SpineCacheLayoutTest.cpp
  CacheFileIdentityTest.cpp
  HeadingCarryTest.cpp
  CarriedDocumentTest.cpp
  HeadingJoinTest.cpp
  SaxStateInArenaTest.cpp
  OwnedBuildRegionTest.cpp
  JpegDownscaleTest.cpp
  PngDownscaleTest.cpp
  JpegAreaAverageTest.cpp
  JpegMcuRowStripTest.cpp
  CompanionCacheTest.cpp
  ImageParkTest.cpp
  ImageFileFaultTest.cpp
  StoredEntryDecodeTest.cpp
  PlaceholderOnlyScopeTest.cpp
  Gray8PictureTest.cpp
  ImageDitherPlacementTest.cpp
  PixelCacheSizeTest.cpp
  PixelCacheWriteTest.cpp
  PngHeapGateTest.cpp
  WarmRefusalStopTest.cpp
  WarmStopsForInputTest.cpp
  BufferedPrintTest.cpp
  VerticalPageTest.cpp
  PageWindowReadTest.cpp
  ImageOnlyPageTest.cpp
  VerticalLayoutTest.cpp
  VerticalRulesTest.cpp
  BidiRulesTest.cpp
  LongBlockSplitTest.cpp
  ShapingRulesTest.cpp
  JoinerParseTest.cpp
  IndicRulesTest.cpp
  ShapingStatusTest.cpp
  IndicPackHyphenationTest.cpp
  CoverPipelineTest.cpp
  CoverWrapperTest.cpp
  CoverFallbackTest.cpp
  SameBookTest.cpp
  ProgressMapperTest.cpp
  ProgressMapperRoundTripTest.cpp
  KOReaderPositionsTest.cpp
  XPathExtractionTest.cpp
  VisibleTextTest.cpp
  VisibleTextOffsetLutTest.cpp
  TextNodeRulesTest.cpp
  BookFontsTest.cpp
  CssSheetRangesTest.cpp
  CssReadFailureTest.cpp
  ArchiveReadErrorTest.cpp
  ArenaPagesTest.cpp
  BodySizeTest.cpp
  FirstOpenIndexingTest.cpp
  FirstChapterTest.cpp
  TocPassTest.cpp
  BoxLayoutTest.cpp
  LentBuildTeardownTest.cpp
  LentTableLayoutTest.cpp
  GridTablePageFlowTest.cpp
  TableColumnsTest.cpp
  StyleMemoLayoutTest.cpp
  PageLineArenaTest.cpp
  # A book's embedded body font (Publisher Fonts): the probe and the extraction. Its SHA-1 comes from
  # test/shims/wolfssl, standing in for wolfCrypt.
  ${REPO_ROOT}/lib/Epub/Epub/BookFonts.cpp
  # The reader's navigation target: resolves a saved position, or a turn off a page laid out alone, against a built
  # Section.
  ${REPO_ROOT}/src/activities/reader/EpubNavigationTarget.cpp
  ${REPO_ROOT}/src/activities/reader/ChapterJump.cpp
  # The files of a chapter, for its page counter.
  ${REPO_ROOT}/src/activities/reader/ChapterBounds.cpp
  ${REPO_ROOT}/src/activities/reader/PageElementKey.cpp
  # Where a page's links stand, for the taps on them.
  ${REPO_ROOT}/src/activities/reader/PageLinkBoxes.cpp
  # Starred pages through a relayout, by the KOReader mappers below.
  ${REPO_ROOT}/src/StarAnchoring.cpp
  ${REPO_ROOT}/src/BookmarkStore.cpp
  ${REPO_ROOT}/src/BookmarkFile.cpp
  # The old TXT reader's state, which places its bookmarks by a Section's offsets.
  ${REPO_ROOT}/src/TxtStateMigration.cpp
  # lib/KOReaderSync position mapping: needs only the Epub and the SAX parser, not the network.
  ${REPO_ROOT}/lib/KOReaderSync/ProgressMapper.cpp
  ${REPO_ROOT}/lib/KOReaderSync/ChapterXPathIndexer.cpp
  ${REPO_ROOT}/lib/KOReaderSync/ChapterXPathIndexerInternal.cpp
  ${REPO_ROOT}/lib/KOReaderSync/ChapterXPathForwardMapper.cpp
  ${REPO_ROOT}/lib/KOReaderSync/ChapterXPathReverseMapper.cpp
  # No-op HeapTrack: PipelineRunner brackets the dump read-back with pause/resume, and the gtest
  # binary must NOT get the real one (it overrides malloc/free process-wide). The two dump
  # targets pick their own implementation, so this cannot be moved into PIPELINE_SOURCES.
  HeapTrackStub.cpp
  # Refuses large blocks as a fragmented device heap would, and tracks the live heap
  # (FirstOpenIndexingTest). Unarmed it only counts.
  ${REPO_ROOT}/test/book_metadata_cache/AllocationRefusal.cpp
  ${PIPELINE_SOURCES}
)
target_include_directories(EpubPipelineTest PRIVATE ${PIPELINE_INCLUDES}
  # src/StarAnchoring.cpp names the mappers as the firmware does, without the lib/ prefix.
  ${REPO_ROOT}/lib/KOReaderSync)
target_compile_definitions(EpubPipelineTest PRIVATE
  CORPUS_DIR="${REPO_ROOT}/test/epubs"
  GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/goldens"
  JPEG_FIXTURE_DIR="${REPO_ROOT}/test/jpeg_decoder/fixtures"
  PNG_FIXTURE_DIR="${REPO_ROOT}/test/png_decoder/fixtures"
  FONT_FIXTURE_DIR="${REPO_ROOT}/lib/EpdFont/builtinFonts/source"
  HYPHENATION_PACK_DIR="${REPO_ROOT}/assets/sd-fonts"
  ENABLE_SERIAL_LOG=1
  LOG_LEVEL=2
  # LongChapterPageTablesTest refuses build-table chunks on purpose (see ChunkedVector.h). The
  # hook is inert until a test arms it; firmware and the dump tools never define it.
  CHUNKED_VECTOR_FAULT_INJECTION
  # TableCellTextHeapTest refuses table cells their text (ChapterHtmlSlimParser::makeCellText), a grid row its line lists,
  # and a table's row, cell-list and fragment growth (reserveRowCell, layoutTableRow, reservePackerRows,
  # flushTableFragment). Inert otherwise.
  TABLE_CELL_FAULT_INJECTION
  # LostInChapterTest refuses the n-th line of text (ParsedText::emitLine). Inert otherwise.
  LINE_FAULT_INJECTION
  # BlockImageHeapTest refuses block images their ImageBlock (ChapterHtmlSlimParser::placeImageWithBlockSpacing).
  BLOCK_IMAGE_FAULT_INJECTION
  # PageHeapTest refuses the build its pages (ChapterHtmlSlimParser::ensurePage) and its text block (startNewTextBlock).
  # Inert otherwise.
  PAGE_FAULT_INJECTION
  # SectionSetupHeapTest refuses the build's setup its parser and its TOC anchor pool (Section::runBuildSetup). Inert otherwise.
  SECTION_SETUP_FAULT_INJECTION
  # PageHeapTest refuses a page its n-th element (ChapterHtmlSlimParser::addPageElement). Inert otherwise.
  ELEMENT_FAULT_INJECTION
  # StackHeapTest refuses the n-th push onto a per-element stack (ChapterHtmlSlimParser::pushOrStop). Inert otherwise.
  STACK_FAULT_INJECTION
  # CssSheetRangesTest refuses the stylesheet table its heap block, at a load or in the compile (CssParser.h). Inert
  # otherwise.
  CSS_SHEET_TABLE_FAULT_INJECTION
  # Central-directory walk counters (ZipFile.h), for the tests that bound them. Inert otherwise.
  ZIP_FILE_SCAN_STATS
  # A rewound build-arena block is filled (BuildArena.h), so a line or page used or destroyed after its block was given
  # back fails here. The trace hooks it also compiles in stay null.
  BUILD_ARENA_TRACE=1
)
target_link_libraries(EpubPipelineTest PRIVATE
  crosspoint_test_common
  SaxParser
  GTest::gtest_main
)
gtest_discover_tests(EpubPipelineTest PROPERTIES TIMEOUT 300)

# HeapTrack overrides malloc/free process-wide — CLI tool only, never the gtest.
add_executable(epub_pipeline_dump
  DumpMain.cpp
  HeapTrack.cpp
  ${PIPELINE_SOURCES}
)
target_include_directories(epub_pipeline_dump PRIVATE ${PIPELINE_INCLUDES})
target_compile_definitions(epub_pipeline_dump PRIVATE
  ENABLE_SERIAL_LOG=1
  LOG_LEVEL=2
)
target_link_libraries(epub_pipeline_dump PRIVATE
  crosspoint_test_common
  SaxParser
)

# Heap-peak regression gate (memory audit 2026-09, R5): the dump tool's --bench peak, per
# fixture and build mode, against test/epub_pipeline/heap_peak_baseline.txt. See heap_peak_check.py.
# Not registered under ASan: HeapTrack's malloc interposer segfaults against ASan's own before
# main(), and a sanitizer build's peaks are not comparable to the baseline anyway.
if(NOT CMAKE_CXX_FLAGS MATCHES "-fsanitize=[^ ]*address")
  add_test(NAME HeapPeakRegression
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/heap_peak_check.py
            $<TARGET_FILE:epub_pipeline_dump> ${REPO_ROOT}/test
            ${CMAKE_CURRENT_SOURCE_DIR}/heap_peak_baseline.txt
  )
  set_tests_properties(HeapPeakRegression PROPERTIES TIMEOUT 600)
endif()
add_test(NAME HeapPeakCheckScript
  COMMAND ${Python3_EXECUTABLE} -m unittest discover -s ${CMAKE_CURRENT_SOURCE_DIR} -v
)

# Exact allocation inventory of section builds (memory audit 2026-09): the heap profiler's
# per-build window plus BuildArena's host-only trace hooks, with debug info and frame pointers so
# every site symbolizes to file:line (inline chains included). See InventoryMain.cpp and
# inventory_report.py. Not a test: built on request (--target epub_build_inventory), and run by hand.
add_executable(epub_build_inventory EXCLUDE_FROM_ALL
  InventoryMain.cpp
  HeapTrack.cpp
  ${PIPELINE_SOURCES}
)
target_include_directories(epub_build_inventory PRIVATE ${PIPELINE_INCLUDES})
target_compile_definitions(epub_build_inventory PRIVATE
  ENABLE_SERIAL_LOG=1
  LOG_LEVEL=1
  BUILD_ARENA_TRACE=1
)
target_compile_options(epub_build_inventory PRIVATE -O2 -g -fno-omit-frame-pointer -fno-ipa-icf)
target_link_libraries(epub_build_inventory PRIVATE
  crosspoint_test_common
  SaxParser
  ${CMAKE_DL_LIBS}
)

# Same dump tool without the process-wide malloc/free override, which deadlocks
# under the MinGW runtime. --bench heap numbers read 0 here; everything else is
# identical, so this is the variant to use when diagnosing layout on Windows. Built on request, like the inventory.
add_executable(epub_pipeline_dump_noheap EXCLUDE_FROM_ALL
  DumpMain.cpp
  HeapTrackStub.cpp
  ${PIPELINE_SOURCES}
)
target_include_directories(epub_pipeline_dump_noheap PRIVATE ${PIPELINE_INCLUDES})
target_compile_definitions(epub_pipeline_dump_noheap PRIVATE
  ENABLE_SERIAL_LOG=1
  LOG_LEVEL=2
)
target_link_libraries(epub_pipeline_dump_noheap PRIVATE
  crosspoint_test_common
  SaxParser
)

# A protected book through the whole pipeline: the real lib/BookProtection in place of
# BookProtectionStub.cpp, OpenSSL standing in for the chip's AES and wolfCrypt
# (test/book_protection/shims), and protected/HalClock.h for the loan clock. Skipped without OpenSSL.
find_package(OpenSSL)
if(OPENSSL_FOUND)
  set(PROTECTED_PIPELINE_SOURCES ${PIPELINE_SOURCES})
  list(REMOVE_ITEM PROTECTED_PIPELINE_SOURCES BookProtectionStub.cpp)
  add_executable(EpubProtectedPipelineTest
    ProtectedBookPipelineTest.cpp
    HeapTrackStub.cpp
    ${REPO_ROOT}/lib/BookProtection/AesCbcCipher.cpp
    ${REPO_ROOT}/lib/BookProtection/BookKey.cpp
    ${REPO_ROOT}/lib/BookProtection/BookSession.cpp
    ${REPO_ROOT}/lib/BookProtection/CacheAtRest.cpp
    ${REPO_ROOT}/lib/BookProtection/EncryptionXmlParser.cpp
    ${REPO_ROOT}/lib/BookProtection/ProtectionManifest.cpp
    ${REPO_ROOT}/lib/DeviceSecret/DeviceSecret.cpp
    ${PROTECTED_PIPELINE_SOURCES}
  )
  target_include_directories(EpubProtectedPipelineTest PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/protected
    ${REPO_ROOT}/test/book_protection/shims
    ${REPO_ROOT}/test/book_protection
    ${PIPELINE_INCLUDES}
    ${REPO_ROOT}/lib/DeviceSecret
  )
  target_compile_definitions(EpubProtectedPipelineTest PRIVATE
    CORPUS_DIR="${REPO_ROOT}/test/epubs"
    FIXTURE_EPUB="${REPO_ROOT}/test/fixtures/moby-dick.epub"
    ENABLE_SERIAL_LOG=1
    LOG_LEVEL=2
  )
  target_link_libraries(EpubProtectedPipelineTest PRIVATE
    crosspoint_test_common
    SaxParser
    OpenSSL::Crypto
    GTest::gtest_main
  )
  gtest_discover_tests(EpubProtectedPipelineTest PROPERTIES TIMEOUT 300)
endif()
