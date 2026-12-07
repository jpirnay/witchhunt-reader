add_executable(FinishedCoverMarkTest
  FinishedCoverMarkTest.cpp
)

target_include_directories(FinishedCoverMarkTest PRIVATE
  ${REPO_ROOT}/src
)

target_link_libraries(FinishedCoverMarkTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(FinishedCoverMarkTest)
