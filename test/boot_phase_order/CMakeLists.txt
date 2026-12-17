add_executable(BootPhaseOrderTest
  BootPhaseOrderTest.cpp
)

# Pure C++, like BootDiagRingTest: no shim, no HAL.
target_include_directories(BootPhaseOrderTest PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/../../src
)

target_link_libraries(BootPhaseOrderTest PRIVATE
  GTest::gtest_main
)

gtest_discover_tests(BootPhaseOrderTest)
