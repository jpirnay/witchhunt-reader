add_executable(WifiJoinTallyTest
  WifiJoinTallyTest.cpp
)

target_include_directories(WifiJoinTallyTest PRIVATE
  ${REPO_ROOT}/src
)

target_link_libraries(WifiJoinTallyTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(WifiJoinTallyTest)
