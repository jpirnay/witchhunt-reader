add_executable(UsbHostReturnTest
  UsbHostReturnTest.cpp
)

target_link_libraries(UsbHostReturnTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(UsbHostReturnTest)
