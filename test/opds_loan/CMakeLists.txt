add_executable(OpdsLoanTest
  OpdsLoanTest.cpp
  ${REPO_ROOT}/lib/FsHelpers/FileReplace.cpp
  ${REPO_ROOT}/src/util/OpdsLoan.cpp
)

target_include_directories(OpdsLoanTest PRIVATE
  # In-memory HalStorage.h whose renames and removes can be made to fail; shadows the test/shims stub.
  ${REPO_ROOT}/test/file_replace
  ${REPO_ROOT}/lib/BookProtection
  ${REPO_ROOT}/lib/FsHelpers
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/src
  ${REPO_ROOT}/test/shims
)

target_link_libraries(OpdsLoanTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(OpdsLoanTest)
