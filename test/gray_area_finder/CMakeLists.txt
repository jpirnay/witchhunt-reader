add_executable(GrayAreaFinderTest
  GrayAreaFinderTest.cpp
)

target_include_directories(GrayAreaFinderTest PRIVATE
  ${REPO_ROOT}/src/activities/reader
)

target_link_libraries(GrayAreaFinderTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(GrayAreaFinderTest)
