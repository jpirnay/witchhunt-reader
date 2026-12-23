add_executable(IdleClockTest
  IdleClockTest.cpp
)

target_include_directories(IdleClockTest PRIVATE
  ${REPO_ROOT}/lib/hal
)

target_link_libraries(IdleClockTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(IdleClockTest)
