add_executable(ProgressComparisonTest
  ProgressComparisonTest.cpp
  LastPushCacheTest.cpp
  LastPushFileTest.cpp
  ${REPO_ROOT}/lib/KOReaderSync/ProgressComparison.cpp
  ${REPO_ROOT}/lib/FsHelpers/RecordFile.cpp
  ${REPO_ROOT}/src/activities/reader/LastPushFile.cpp
  ${REPO_ROOT}/test/zip_entry_reader/LoggingStub.cpp
)

target_include_directories(ProgressComparisonTest PRIVATE
  # stdio-backed HalStorage.h; must shadow the test/shims stub, which cannot open files.
  ${REPO_ROOT}/test/zip_entry_reader
  ${REPO_ROOT}/test/shims
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/src/activities/reader
  ${REPO_ROOT}/lib
  ${REPO_ROOT}/lib/Epub
  ${REPO_ROOT}/lib/KOReaderSync
  ${REPO_ROOT}/lib/FsHelpers
)

# Inside the build tree, so two checkouts testing at once do not share a folder in /tmp.
target_compile_definitions(ProgressComparisonTest PRIVATE LAST_PUSH_ROOT="${CMAKE_CURRENT_BINARY_DIR}/last_push")

target_link_libraries(ProgressComparisonTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(ProgressComparisonTest)
