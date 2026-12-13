add_executable(FileIndexTest
  FileIndexTest.cpp
  ${REPO_ROOT}/lib/FileIndex/FileIndex.cpp
  ${REPO_ROOT}/lib/FsHelpers/NaturalSort.cpp
)

# Relative: each test runs in a temp folder of its own (FileIndexTest.cpp), and the index's scratch
# files live beside its index files.
target_compile_definitions(FileIndexTest PRIVATE FILE_INDEX_DIR="fileindex")

target_include_directories(FileIndexTest PRIVATE
  # stdio-backed HalStorage.h; must shadow the test/shims stub, which cannot open files.
  ${REPO_ROOT}/test/zip_entry_reader
  ${REPO_ROOT}/test/shims
  ${REPO_ROOT}/lib/FileIndex
  ${REPO_ROOT}/lib/FsHelpers
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/lib/Memory
  # Last: only for its esp_heap_caps.h, whose largest block and free heap a test can set (HeapFit.h).
  ${REPO_ROOT}/test/epub_pipeline
)

target_link_libraries(FileIndexTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(FileIndexTest)
