# FontCatalogFile over an in-memory card: the font manifest's families kept there record by record, one read back at a
# time, and the rows a list shows of them.
add_executable(FontCatalogFileTest
  FontCatalogFileTest.cpp
  # Counts the bytes held, and can refuse a nothrow allocation.
  HeapMeter.cpp
  ${REPO_ROOT}/src/util/FontCatalog.cpp
  ${REPO_ROOT}/src/util/FontCatalogFile.cpp
  ${REPO_ROOT}/src/util/FontManifestReader.cpp
  ${REPO_ROOT}/lib/JsonParser/FontManifestParser.cpp
  ${REPO_ROOT}/lib/JsonParser/StreamingJsonParser.cpp
  ${REPO_ROOT}/lib/Utf8/Utf8.cpp
)

target_include_directories(FontCatalogFileTest PRIVATE
  # The in-memory card, ahead of test/shims' HalStorage.h, which cannot open a file by its path.
  ${REPO_ROOT}/test/file_replace
  ${REPO_ROOT}/test/shims
  ${REPO_ROOT}/src/util
  ${REPO_ROOT}/lib/JsonParser
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/lib/Utf8
)

target_compile_definitions(FontCatalogFileTest PRIVATE
  FONT_MANIFEST_V3_PATH="${REPO_ROOT}/assets/sd-fonts/fonts-v3.json"
)

target_link_libraries(FontCatalogFileTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(FontCatalogFileTest)
