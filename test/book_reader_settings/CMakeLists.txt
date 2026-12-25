add_executable(BookReaderSettingsTest
  BookReaderSettingsTest.cpp
  ${REPO_ROOT}/src/BookReaderSettings.cpp
  # BookReaderOverrides::get() and setFromStored(), with what its file half links.
  ${REPO_ROOT}/src/BookReaderOverrides.cpp
  ${REPO_ROOT}/lib/FsHelpers/FileReplace.cpp
  ${REPO_ROOT}/test/zip_entry_reader/LoggingStub.cpp
)

target_include_directories(BookReaderSettingsTest PRIVATE
  # stdio-backed HalStorage.h, which CrossPointSettings.h also pulls in; must shadow the test/shims stub.
  ${REPO_ROOT}/test/zip_entry_reader
  ${REPO_ROOT}/src
  ${REPO_ROOT}/lib/Epub
  ${REPO_ROOT}/lib/FsHelpers
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/test/shims
)

target_link_libraries(BookReaderSettingsTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(BookReaderSettingsTest)
