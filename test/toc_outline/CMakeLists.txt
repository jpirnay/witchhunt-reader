add_executable(TocOutlineTest
  TocOutlineTest.cpp
  ${REPO_ROOT}/src/activities/reader/TocOutline.cpp
)

target_include_directories(TocOutlineTest PRIVATE
  ${REPO_ROOT}/src
)

target_link_libraries(TocOutlineTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(TocOutlineTest)
