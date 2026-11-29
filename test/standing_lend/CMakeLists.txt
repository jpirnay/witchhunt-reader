add_executable(StandingLendTest
  StandingLendTest.cpp
)

target_include_directories(StandingLendTest PRIVATE
  ${REPO_ROOT}/lib/hal
)

target_link_libraries(StandingLendTest PRIVATE
  GTest::gtest_main
)

gtest_discover_tests(StandingLendTest)
