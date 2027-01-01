add_executable(WifiJoinVerdictTest
  WifiJoinVerdictTest.cpp
)

target_include_directories(WifiJoinVerdictTest PRIVATE
  ${REPO_ROOT}/src
)

target_link_libraries(WifiJoinVerdictTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(WifiJoinVerdictTest)
