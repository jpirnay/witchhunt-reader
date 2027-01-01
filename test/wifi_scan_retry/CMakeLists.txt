add_executable(WifiScanRetryTest
  WifiScanRetryTest.cpp
)

target_include_directories(WifiScanRetryTest PRIVATE
  ${REPO_ROOT}/src
)

target_link_libraries(WifiScanRetryTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(WifiScanRetryTest)
