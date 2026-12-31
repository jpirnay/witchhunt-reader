add_executable(LowBatteryTest
  LowBatteryTest.cpp
)

target_include_directories(LowBatteryTest PRIVATE
  ${REPO_ROOT}/src
)

target_link_libraries(LowBatteryTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(LowBatteryTest)
