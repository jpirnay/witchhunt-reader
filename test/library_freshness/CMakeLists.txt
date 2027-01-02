add_executable(LibraryFreshnessTest
  LibraryFreshnessTest.cpp
  ${REPO_ROOT}/src/activities/home/FileBrowserModel.cpp
  ${REPO_ROOT}/src/activities/home/FolderCountMemo.cpp
  ${REPO_ROOT}/src/activities/home/FolderSearch.cpp
  ${REPO_ROOT}/src/activities/home/FoundRows.cpp
  ${REPO_ROOT}/src/activities/home/LibraryFreshness.cpp
  ${REPO_ROOT}/lib/CooperativeAbort/CooperativeAbort.cpp
  ${REPO_ROOT}/lib/FsHelpers/FsHelpers.cpp
  ${REPO_ROOT}/lib/FsHelpers/NaturalSort.cpp
  ${REPO_ROOT}/lib/LibraryIndex/LibraryBlob.cpp
  ${REPO_ROOT}/lib/LibraryIndex/LibraryBuilder.cpp
  ${REPO_ROOT}/lib/LibraryIndex/LibraryIndexReader.cpp
  ${REPO_ROOT}/lib/LibraryIndex/LibraryJoin.cpp
  ${REPO_ROOT}/lib/LibraryIndex/LibraryKeys.cpp
  ${REPO_ROOT}/lib/LibraryIndex/LibraryPresence.cpp
  ${REPO_ROOT}/lib/LibraryIndex/LibraryPublish.cpp
  ${REPO_ROOT}/lib/LibraryIndex/LibrarySearch.cpp
  ${REPO_ROOT}/lib/Utf8/Utf8.cpp
  ${REPO_ROOT}/test/zip_entry_reader/LoggingStub.cpp
)

# Relative: each test runs in a temp folder of its own, its card.
target_compile_definitions(LibraryFreshnessTest PRIVATE LIBRARY_INDEX_DIR=".crosspoint/library"
  SEARCH_RESULTS_DIR=".crosspoint/search_0")

target_include_directories(LibraryFreshnessTest PRIVATE
  # The fake FileIndex.h, ahead of everything, as in file_browser_model.
  ${REPO_ROOT}/test/file_browser_model
  # stdio-backed HalStorage.h; must shadow the test/shims stub, which cannot open files.
  ${REPO_ROOT}/test/zip_entry_reader
  # I18n.h stub: tr() gives the key's name.
  ${REPO_ROOT}/test/epub_pipeline
  ${REPO_ROOT}/test/shims
  ${REPO_ROOT}/src
  ${REPO_ROOT}/src/activities/home
  ${REPO_ROOT}/lib/CooperativeAbort
  ${REPO_ROOT}/lib/FsHelpers
  ${REPO_ROOT}/lib/LibraryIndex
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/lib/Serialization
  ${REPO_ROOT}/lib/Utf8
)

target_link_libraries(LibraryFreshnessTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(LibraryFreshnessTest)
