add_executable(ChipLockTest
  ChipLockTest.cpp
)

target_include_directories(ChipLockTest PRIVATE
  ${REPO_ROOT}/lib/hal
)

target_link_libraries(ChipLockTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(ChipLockTest)
