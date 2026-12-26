add_executable(OpdsOlderCopyTest
  OpdsOlderCopyTest.cpp
  ${REPO_ROOT}/lib/FsHelpers/FreePath.cpp
  ${REPO_ROOT}/src/util/OpdsOlderCopy.cpp
)

target_include_directories(OpdsOlderCopyTest PRIVATE
  # Epub.h with the books' package metadata from a table; shadows the library's.
  ${CMAKE_CURRENT_SOURCE_DIR}
  # In-memory HalStorage.h with FAT's case-blind names; shadows the test/shims stub.
  ${REPO_ROOT}/test/file_replace
  ${REPO_ROOT}/lib/Epub
  ${REPO_ROOT}/lib/FsHelpers
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/src
  ${REPO_ROOT}/test/shims
)

target_link_libraries(OpdsOlderCopyTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(OpdsOlderCopyTest)
