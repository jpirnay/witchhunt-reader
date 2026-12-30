add_executable(LogSpoolTest
  LogSpoolTest.cpp
)

target_include_directories(LogSpoolTest PRIVATE
  ${REPO_ROOT}/lib/hal
)

target_link_libraries(LogSpoolTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(LogSpoolTest)
