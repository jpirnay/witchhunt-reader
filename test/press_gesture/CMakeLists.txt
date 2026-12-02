add_executable(PressGestureTest
  PressGestureTest.cpp
  ${REPO_ROOT}/src/util/PressGesture.cpp
)

target_include_directories(PressGestureTest PRIVATE
  ${REPO_ROOT}/src
)

target_link_libraries(PressGestureTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(PressGestureTest)
