# lib/hal/HalGPIO.cpp itself, on a made-up touch board. stubs/ stands in for the SDK's input driver, the chip and
# FreeRTOS.
add_executable(HalGpioTest
  HalGpioTest.cpp
  ${REPO_ROOT}/lib/hal/HalGPIO.cpp
)

target_include_directories(HalGpioTest BEFORE PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/stubs
)
target_include_directories(HalGpioTest PRIVATE
  ${REPO_ROOT}/lib/hal
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/test/shims
)

target_link_libraries(HalGpioTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(HalGpioTest)
