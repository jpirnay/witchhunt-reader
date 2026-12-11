add_executable(PanelCornersTest
  PanelCornersTest.cpp
)

target_include_directories(PanelCornersTest PRIVATE
  ${REPO_ROOT}/lib/GfxRenderer
)

target_link_libraries(PanelCornersTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(PanelCornersTest)
