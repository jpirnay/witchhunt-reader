add_executable(ProgressPpbTest
  ProgressPpbTest.cpp
  BookEndTest.cpp
)

target_include_directories(ProgressPpbTest PRIVATE
  ${REPO_ROOT}/lib/Epub
  # util/PrintfDouble.h, activities/reader/BookEnd.h
  ${REPO_ROOT}/src
)

target_link_libraries(ProgressPpbTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(ProgressPpbTest)
