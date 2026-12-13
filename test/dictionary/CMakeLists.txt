add_executable(DictionaryTest
  DictionaryTest.cpp
  ${REPO_ROOT}/src/util/Dictionary.cpp
  ${REPO_ROOT}/src/util/DictionaryRegistry.cpp
  ${REPO_ROOT}/src/util/DictZip.cpp
  ${REPO_ROOT}/lib/Utf8/Utf8.cpp
  ${REPO_ROOT}/test/zip_entry_reader/LoggingStub.cpp
  # Counts operator-new blocks, so the lent-arena tests can show a dictzip lookup takes none of its scratch from the
  # heap; and refuses large ones on request.
  ${REPO_ROOT}/test/book_metadata_cache/AllocationRefusal.cpp
)

target_include_directories(DictionaryTest PRIVATE
  ${REPO_ROOT}/test/zip_entry_reader   # HalStorage.h with real file + directory I/O
  ${REPO_ROOT}/test/shims              # Print.h, HardwareSerial.h, WString.h, Arduino.h
  ${REPO_ROOT}/src/util
  ${REPO_ROOT}/lib/InflateReader
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/lib/Utf8
)

# The registry scans absolute SD roots (/dictionaries, /.dictionaries). Redirect
# both into the build tree so the test owns a writable copy -- sidecars are
# written next to the index, so the fixture cannot be read in place.
set(DICT_TEST_ROOT "${CMAKE_CURRENT_BINARY_DIR}/sdroot")
target_compile_definitions(DictionaryTest PRIVATE
  DICTIONARY_ROOT_PREFIX="${DICT_TEST_ROOT}"
  DICT_TEST_ROOT="${DICT_TEST_ROOT}"
  DICT_FIXTURE_DIR="${REPO_ROOT}/test/fixtures/dictionary"
)

target_link_libraries(DictionaryTest PRIVATE
  crosspoint_test_common
  inflate_reader_host
  GTest::gtest_main
)

# gtest_discover_tests runs every case as its own ctest process, and they all
# share the one SD root above -- which each process wipes and repopulates on
# entry. A resource lock serialises them so no run pulls the directory out from
# under another; the whole suite takes a few milliseconds, so nothing is lost.
gtest_discover_tests(DictionaryTest PROPERTIES RESOURCE_LOCK dictionary_sd_root)

# The HTML normalizer needs nothing but a Print sink, so it is covered on its
# own -- and against the real SaxParser, which is the only way to prove the
# repairs it deliberately leaves to the parser are actually made there.
add_executable(DictHtmlNormalizeTest
  DictHtmlNormalizeTest.cpp
  ${REPO_ROOT}/src/util/DictHtmlNormalize.cpp
)

target_include_directories(DictHtmlNormalizeTest PRIVATE
  ${REPO_ROOT}/test/shims
  ${REPO_ROOT}/src/util
)

target_link_libraries(DictHtmlNormalizeTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
  SaxParser
)

gtest_discover_tests(DictHtmlNormalizeTest)

# The plain-text fallback is a pure string transform over the shared HTML entity
# table, so it needs neither storage nor a renderer.
add_executable(HtmlToPlainTextTest
  HtmlToPlainTextTest.cpp
  ${REPO_ROOT}/src/util/HtmlToPlainText.cpp
  ${REPO_ROOT}/lib/Epub/Epub/htmlEntities.cpp
)

target_include_directories(HtmlToPlainTextTest PRIVATE
  ${REPO_ROOT}/test/shims
  ${REPO_ROOT}/src/util
  ${REPO_ROOT}/lib/Epub
)

target_link_libraries(HtmlToPlainTextTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(HtmlToPlainTextTest)

# The run of CJK text a lookup starts on: pure string logic, no storage. It includes Dictionary.h
# only for the constant it asserts against.
add_executable(CjkLookupRunTest
  CjkLookupRunTest.cpp
  ${REPO_ROOT}/src/util/CjkLookupRun.cpp
  ${REPO_ROOT}/lib/Utf8/Utf8.cpp
)

target_include_directories(CjkLookupRunTest PRIVATE
  ${REPO_ROOT}/test/zip_entry_reader   # HalStorage.h, which Dictionary.h includes
  ${REPO_ROOT}/test/shims
  ${REPO_ROOT}/src/util
  ${REPO_ROOT}/lib/Utf8
)

target_link_libraries(CjkLookupRunTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(CjkLookupRunTest)

# The font a definition is drawn in: a choice over the definition's characters and two fonts' answers, which the test
# gives as sets.
add_executable(DefinitionFontTest
  DefinitionFontTest.cpp
  ${REPO_ROOT}/lib/Utf8/Utf8.cpp
)

target_include_directories(DefinitionFontTest PRIVATE
  ${REPO_ROOT}/src/util
  ${REPO_ROOT}/lib/Utf8
)

target_link_libraries(DefinitionFontTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(DefinitionFontTest)

# The words of a line of a plain definition, as word selection in it takes them: blanks, and a word per Han or kana
# character.
add_executable(PlainWordsTest
  PlainWordsTest.cpp
  ${REPO_ROOT}/lib/Utf8/Utf8.cpp
)

target_include_directories(PlainWordsTest PRIVATE
  ${REPO_ROOT}/src/util
  ${REPO_ROOT}/lib/Utf8
)

target_link_libraries(PlainWordsTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(PlainWordsTest)

# A seeded random oracle for the CJK prefix search: 40 generated dictionaries, checked against tables
# built from their source data. It owns its own SD root, so it needs no lock against DictionaryTest.
set(DICT_ORACLE_ROOT "${CMAKE_CURRENT_BINARY_DIR}/sdroot_oracle")
add_executable(DictionaryOracleTest
  DictionaryOracleTest.cpp
  ${REPO_ROOT}/src/util/Dictionary.cpp
  ${REPO_ROOT}/src/util/DictionaryRegistry.cpp
  ${REPO_ROOT}/src/util/DictZip.cpp
  ${REPO_ROOT}/lib/Utf8/Utf8.cpp
  ${REPO_ROOT}/test/zip_entry_reader/LoggingStub.cpp
)

target_include_directories(DictionaryOracleTest PRIVATE
  ${REPO_ROOT}/test/zip_entry_reader
  ${REPO_ROOT}/test/shims
  ${REPO_ROOT}/src/util
  ${REPO_ROOT}/lib/InflateReader
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/lib/Utf8
)

target_compile_definitions(DictionaryOracleTest PRIVATE
  DICTIONARY_ROOT_PREFIX="${DICT_ORACLE_ROOT}"
  DICT_TEST_ROOT="${DICT_ORACLE_ROOT}"
)

target_link_libraries(DictionaryOracleTest PRIVATE
  crosspoint_test_common
  inflate_reader_host
  GTest::gtest_main
)

gtest_discover_tests(DictionaryOracleTest)
