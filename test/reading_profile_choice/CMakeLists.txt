add_executable(ReadingProfileChoiceTest
  ReadingProfileChoiceTest.cpp
  ${REPO_ROOT}/src/ReadingProfileChoice.cpp
  ${REPO_ROOT}/src/BookReaderSettings.cpp
  ${REPO_ROOT}/src/ReadingProfiles.cpp
  ${REPO_ROOT}/lib/Utf8/Utf8.cpp
  # BookReaderOverrides::get() and setFromStored(), with what its file half links.
  ${REPO_ROOT}/src/BookReaderOverrides.cpp
  ${REPO_ROOT}/lib/FsHelpers/FileReplace.cpp
  ${REPO_ROOT}/test/zip_entry_reader/LoggingStub.cpp
)

target_include_directories(ReadingProfileChoiceTest PRIVATE
  # stdio-backed HalStorage.h, which CrossPointSettings.h also pulls in; must shadow the test/shims stub.
  ${REPO_ROOT}/test/zip_entry_reader
  ${REPO_ROOT}/src
  ${REPO_ROOT}/lib/Epub
  ${REPO_ROOT}/freeink-sdk/libs/ui/FreeInkUI/include  # ReaderLayoutControls.h's sheet
  ${REPO_ROOT}/lib/FsHelpers
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/lib/Utf8
  ${REPO_ROOT}/test/shims
  ${REPO_ROOT}/test/epub_pipeline  # last: only for its esp_heap_caps.h stub (HeapFit.h)
)

# profiles.bin goes to ./card: each test makes a folder of its own inside the build tree the current one.
target_compile_definitions(ReadingProfileChoiceTest PRIVATE
  READING_PROFILES_DIR="card"
  READING_PROFILE_CHOICE_TEST_ROOT="${CMAKE_CURRENT_BINARY_DIR}/cards"
)

target_link_libraries(ReadingProfileChoiceTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(ReadingProfileChoiceTest)
