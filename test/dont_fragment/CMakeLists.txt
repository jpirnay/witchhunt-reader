add_executable(DontFragmentTest
  DontFragmentTest.cpp
)

target_include_directories(DontFragmentTest PRIVATE
  ${REPO_ROOT}/src/network
)

target_link_libraries(DontFragmentTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(DontFragmentTest)
