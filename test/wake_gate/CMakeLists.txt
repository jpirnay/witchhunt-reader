add_executable(WakeGateTest
  WakeGateTest.cpp
)

target_include_directories(WakeGateTest PRIVATE
  ${REPO_ROOT}/lib/hal
)

target_link_libraries(WakeGateTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(WakeGateTest)
