add_executable(PressSpacingTest
  PressSpacingTest.cpp
  ${REPO_ROOT}/src/util/PressGesture.cpp
)

target_include_directories(PressSpacingTest PRIVATE
  ${REPO_ROOT}/src
)

target_link_libraries(PressSpacingTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(PressSpacingTest)
