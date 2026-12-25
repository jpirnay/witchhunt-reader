add_executable(ReaderBuildSliceTest
  ReaderBuildSliceTest.cpp
)

target_include_directories(ReaderBuildSliceTest PRIVATE
  ${REPO_ROOT}/src/activities/reader
  ${REPO_ROOT}/test/shims
)

target_link_libraries(ReaderBuildSliceTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(ReaderBuildSliceTest)
