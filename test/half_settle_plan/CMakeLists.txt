add_executable(HalfSettlePlanTest
  HalfSettlePlanTest.cpp
)

target_include_directories(HalfSettlePlanTest PRIVATE
  ${REPO_ROOT}/lib/hal
)

target_link_libraries(HalfSettlePlanTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(HalfSettlePlanTest)
