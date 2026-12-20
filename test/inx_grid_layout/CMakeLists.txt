add_executable(InxGridGeometryTest InxGridGeometryTest.cpp)

target_include_directories(InxGridGeometryTest PRIVATE
  ${REPO_ROOT}/src
)

target_link_libraries(InxGridGeometryTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(InxGridGeometryTest)
