# Declaration-level parser tests: inline-style and declaration parsing, no stylesheet
# cache. Pure host code, so they run in the default ctest sweep on any host.
add_executable(CssParserTest
  CssParserTest.cpp
  CssNumberTest.cpp
  ${REPO_ROOT}/test/zip_entry_reader/LoggingStub.cpp
  ${REPO_ROOT}/lib/Epub/Epub/css/CssParser.cpp
  ${REPO_ROOT}/lib/FsHelpers/FsHelpers.cpp
  ${REPO_ROOT}/lib/ZipFile/ZipFile.cpp
  ${REPO_ROOT}/lib/InflateReader/InflateReader.cpp
  ${REPO_ROOT}/lib/uzlib/src/tinflate.c
)

# Firmware's tinflate build (platformio.ini): the memcpy LZ copy.
target_compile_definitions(CssParserTest PRIVATE UZLIB_CONF_USE_MEMCPY=1)

target_include_directories(CssParserTest PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}
  ${REPO_ROOT}
  ${REPO_ROOT}/lib
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/lib/Serialization
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/lib/FsHelpers
  ${REPO_ROOT}/lib/InflateReader
  ${REPO_ROOT}/lib/uzlib/src
  ${REPO_ROOT}/test/zip_entry_reader
  ${REPO_ROOT}/test/shims
  ${REPO_ROOT}/test/epub_pipeline  # last: only for its esp_heap_caps.h stub (HeapFit.h)
)

target_link_libraries(CssParserTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(CssParserTest)

# Shims (HalStorage.h, LoggingStub.cpp with uzlib checksum stubs) are shared
# with the ZipEntryReaderTest harness — keep them in test/zip_entry_reader.
add_executable(EpubCssCacheTest
  CssParserCacheTest.cpp
  ${REPO_ROOT}/test/zip_entry_reader/LoggingStub.cpp
  ${REPO_ROOT}/lib/Epub/Epub/css/CssParser.cpp
  ${REPO_ROOT}/lib/FsHelpers/FsHelpers.cpp
  ${REPO_ROOT}/lib/ZipFile/ZipFile.cpp
  ${REPO_ROOT}/lib/InflateReader/InflateReader.cpp
  ${REPO_ROOT}/lib/uzlib/src/tinflate.c
)

# Firmware's tinflate build (platformio.ini): the memcpy LZ copy.
target_compile_definitions(EpubCssCacheTest PRIVATE UZLIB_CONF_USE_MEMCPY=1)

target_include_directories(EpubCssCacheTest PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}
  ${REPO_ROOT}
  ${REPO_ROOT}/lib
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/lib/Serialization
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/lib/FsHelpers
  ${REPO_ROOT}/lib/InflateReader
  ${REPO_ROOT}/lib/uzlib/src
  ${REPO_ROOT}/test/zip_entry_reader
  ${REPO_ROOT}/test/shims
  ${REPO_ROOT}/test/epub_pipeline  # last: only for its esp_heap_caps.h stub (HeapFit.h)
)

target_compile_definitions(EpubCssCacheTest PRIVATE
  FIXTURE_EPUB="${REPO_ROOT}/test/fixtures/test_large_css.epub"
)

target_link_libraries(EpubCssCacheTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(EpubCssCacheTest)

# The compile on a heap of the device's size. Its own binary: it replaces operator new.
add_executable(EpubCssCompileHeapTest
  CssCompileHeapTest.cpp
  ${REPO_ROOT}/test/zip_entry_reader/LoggingStub.cpp
  ${REPO_ROOT}/lib/Epub/Epub/css/CssParser.cpp
  ${REPO_ROOT}/lib/FsHelpers/FsHelpers.cpp
)

target_include_directories(EpubCssCompileHeapTest PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}
  ${REPO_ROOT}
  ${REPO_ROOT}/lib
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/lib/Serialization
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/lib/FsHelpers
  ${REPO_ROOT}/test/zip_entry_reader
  ${REPO_ROOT}/test/shims
  ${REPO_ROOT}/test/epub_pipeline  # last: only for its esp_heap_caps.h stub (HeapFit.h)
)

target_link_libraries(EpubCssCompileHeapTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(EpubCssCompileHeapTest)

# What a chapter build remembers of its elements' styles. Its own binary: it replaces operator new.
add_executable(EpubStyleMemoTest
  StyleMemoTest.cpp
)

target_include_directories(EpubStyleMemoTest PRIVATE
  ${REPO_ROOT}
  ${REPO_ROOT}/lib
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/test/shims
  ${REPO_ROOT}/test/epub_pipeline  # last: only for its esp_heap_caps.h stub (HeapFit.h)
)

target_link_libraries(EpubStyleMemoTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(EpubStyleMemoTest)

# The cascade (which matching rule wins), resolved through every store the resolver serves from:
# an in-RAM parse, the compiled cache through the heap index, and both arena layouts.
add_executable(EpubCssCascadeTest
  CssCascadeTest.cpp
  ${REPO_ROOT}/test/zip_entry_reader/LoggingStub.cpp
  ${REPO_ROOT}/lib/Epub/Epub/css/CssParser.cpp
  ${REPO_ROOT}/lib/FsHelpers/FsHelpers.cpp
)

target_include_directories(EpubCssCascadeTest PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}
  ${REPO_ROOT}
  ${REPO_ROOT}/lib
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/lib/Serialization
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/lib/FsHelpers
  ${REPO_ROOT}/test/zip_entry_reader
  ${REPO_ROOT}/test/shims
  ${REPO_ROOT}/test/epub_pipeline  # last: only for its esp_heap_caps.h stub (HeapFit.h)
)

target_link_libraries(EpubCssCascadeTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(EpubCssCascadeTest)

# Selector census over the EPUBs the tests ship: how common each kind of selector is, and how many
# the resolver can use. Prints CSS_CENSUS lines; see CssCensusTest.cpp. A manual tool, not a test: it
# is not part of the default build or of ctest. Build it with `--target EpubCssCensusTest` and run
# the executable (CSS_CENSUS_DIR points it at another folder of books).
add_executable(EpubCssCensusTest EXCLUDE_FROM_ALL
  CssCensusTest.cpp
  ${REPO_ROOT}/test/zip_entry_reader/LoggingStub.cpp
  ${REPO_ROOT}/lib/Epub/Epub/css/CssParser.cpp
  ${REPO_ROOT}/lib/FsHelpers/FsHelpers.cpp
  ${REPO_ROOT}/lib/ZipFile/ZipFile.cpp
  ${REPO_ROOT}/lib/InflateReader/InflateReader.cpp
  ${REPO_ROOT}/lib/uzlib/src/tinflate.c
)

# Firmware's tinflate build (platformio.ini): the memcpy LZ copy.
target_compile_definitions(EpubCssCensusTest PRIVATE UZLIB_CONF_USE_MEMCPY=1)

target_include_directories(EpubCssCensusTest PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}
  ${REPO_ROOT}
  ${REPO_ROOT}/lib
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/lib/Serialization
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/lib/FsHelpers
  ${REPO_ROOT}/lib/InflateReader
  ${REPO_ROOT}/lib/uzlib/src
  ${REPO_ROOT}/test/zip_entry_reader
  ${REPO_ROOT}/test/shims
  ${REPO_ROOT}/test/epub_pipeline  # last: only for its esp_heap_caps.h stub (HeapFit.h)
)

target_compile_definitions(EpubCssCensusTest PRIVATE
  CORPUS_DIR="${REPO_ROOT}/test/epubs"
  MOBY_DICK_EPUB="${REPO_ROOT}/test/fixtures/moby-dick.epub"
)

target_link_libraries(EpubCssCensusTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)
