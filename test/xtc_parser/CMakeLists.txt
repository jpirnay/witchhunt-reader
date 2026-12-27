add_executable(XtcParserTest
  XtcParserTest.cpp
  XtcChaptersTest.cpp
  ${REPO_ROOT}/lib/Xtc/Xtc/XtcParser.cpp
  ${REPO_ROOT}/test/zip_entry_reader/LoggingStub.cpp
)

target_include_directories(XtcParserTest PRIVATE
  # Real stdio-backed FsFile/Storage (shadows test/shims/HalStorage.h).
  ${REPO_ROOT}/test/zip_entry_reader
  # Arduino shims: Print.h, HardwareSerial.h, WString.h.
  ${REPO_ROOT}/test/shims
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/lib/FsHelpers
  ${REPO_ROOT}/lib/Memory  # HeapFit.h
  ${REPO_ROOT}/lib/Xtc/Xtc
  ${REPO_ROOT}/test/epub_pipeline  # last: only for its esp_heap_caps.h stub (HeapFit.h)
)

target_link_libraries(XtcParserTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(XtcParserTest)

# The covers Xtc makes of a book's first page and the stand-in ones Txt draws, on a stdio-backed card.
add_executable(BookCoverFilesTest
  XtcCoverTest.cpp
  TxtCoverTest.cpp
  ${REPO_ROOT}/lib/Txt/Txt.cpp
  ${REPO_ROOT}/lib/Xtc/Xtc.cpp
  ${REPO_ROOT}/lib/Xtc/Xtc/XtcParser.cpp
  ${REPO_ROOT}/lib/FsHelpers/BookCache.cpp
  ${REPO_ROOT}/lib/FsHelpers/FsHelpers.cpp
  ${REPO_ROOT}/lib/GfxRenderer/Bitmap.cpp
  ${REPO_ROOT}/lib/GfxRenderer/BitmapHelpers.cpp
  ${REPO_ROOT}/lib/GfxRenderer/BitmapRowCache.cpp
  ${REPO_ROOT}/lib/Utf8/Utf8.cpp
  ${REPO_ROOT}/test/zip_entry_reader/LoggingStub.cpp
)

target_include_directories(BookCoverFilesTest PRIVATE
  ${REPO_ROOT}/test/zip_entry_reader
  ${REPO_ROOT}/test/epub_pipeline
  ${REPO_ROOT}/test/shims
  ${REPO_ROOT}/lib/BookProtection
  ${REPO_ROOT}/lib/FsHelpers
  ${REPO_ROOT}/lib/GfxRenderer
  ${REPO_ROOT}/lib/ImageToBmp
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/lib/Serialization
  ${REPO_ROOT}/lib/Txt
  ${REPO_ROOT}/lib/Utf8
  ${REPO_ROOT}/lib/Xtc
  ${REPO_ROOT}/lib/Xtc/Xtc
)

target_link_libraries(BookCoverFilesTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(BookCoverFilesTest)
