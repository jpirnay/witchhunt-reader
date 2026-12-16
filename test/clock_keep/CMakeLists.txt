add_executable(ClockKeepTest
  ClockKeepTest.cpp
)

target_include_directories(ClockKeepTest PRIVATE
  ${REPO_ROOT}/lib/hal
)

target_link_libraries(ClockKeepTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(ClockKeepTest)
