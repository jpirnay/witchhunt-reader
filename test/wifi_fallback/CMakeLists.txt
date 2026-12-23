add_executable(WifiFallbackTest
  WifiFallbackTest.cpp
)

target_include_directories(WifiFallbackTest PRIVATE
  ${REPO_ROOT}/src
)

target_link_libraries(WifiFallbackTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(WifiFallbackTest)
