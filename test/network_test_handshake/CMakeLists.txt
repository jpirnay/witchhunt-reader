add_executable(NetworkTestHandshakeTest
  NetworkTestHandshakeTest.cpp
)

target_include_directories(NetworkTestHandshakeTest PRIVATE
  ${REPO_ROOT}
)

target_link_libraries(NetworkTestHandshakeTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(NetworkTestHandshakeTest)
