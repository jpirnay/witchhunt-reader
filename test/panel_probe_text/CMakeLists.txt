add_executable(PanelProbeTextTest
  PanelProbeTextTest.cpp
)

target_include_directories(PanelProbeTextTest PRIVATE
  ${REPO_ROOT}/src
)

target_link_libraries(PanelProbeTextTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(PanelProbeTextTest)
