add_executable(ReadingProfilesTest
  ReadingProfilesTest.cpp
  LanguageNamesTest.cpp
  ProfileDefaultsTest.cpp
  ${REPO_ROOT}/src/ReadingProfiles.cpp
  ${REPO_ROOT}/src/LanguageNames.cpp
  ${REPO_ROOT}/src/ProfileDefaults.cpp
  ${REPO_ROOT}/src/BookReaderOverrides.cpp
  ${REPO_ROOT}/lib/FsHelpers/FileReplace.cpp
  ${REPO_ROOT}/lib/Utf8/Utf8.cpp
  ${REPO_ROOT}/test/zip_entry_reader/LoggingStub.cpp
)

target_include_directories(ReadingProfilesTest PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}  # its I18n.h
  # stdio-backed HalStorage.h, which CrossPointSettings.h also pulls in; must shadow the test/shims stub.
  ${REPO_ROOT}/test/zip_entry_reader
  ${REPO_ROOT}/src
  ${REPO_ROOT}/lib/Epub
  ${REPO_ROOT}/lib/FsHelpers
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/lib/Utf8
  ${REPO_ROOT}/test/shims
  ${REPO_ROOT}/test/epub_pipeline  # last: only for its esp_heap_caps.h stub (HeapFit.h)
)

# The file goes to ./card: each test makes a folder of its own inside the build tree the current one.
target_compile_definitions(ReadingProfilesTest PRIVATE
  READING_PROFILES_DIR="card"
  READING_PROFILES_TEST_ROOT="${CMAKE_CURRENT_BINARY_DIR}/cards"
)

target_link_libraries(ReadingProfilesTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(ReadingProfilesTest)
