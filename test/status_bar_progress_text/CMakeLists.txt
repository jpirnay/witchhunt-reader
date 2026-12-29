add_executable(StatusBarProgressTextTest
  StatusBarProgressTextTest.cpp
)

target_include_directories(StatusBarProgressTextTest PRIVATE
  ${REPO_ROOT}/src
)

target_link_libraries(StatusBarProgressTextTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(StatusBarProgressTextTest)
