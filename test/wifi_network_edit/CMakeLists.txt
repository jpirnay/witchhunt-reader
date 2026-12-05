# The password a web edit of a saved Wi-Fi network stores (src/network/WifiNetworkEdit.h).
add_executable(WifiNetworkEditTest
  WifiNetworkEditTest.cpp
)

target_include_directories(WifiNetworkEditTest PRIVATE
  ${REPO_ROOT}/src
)

target_link_libraries(WifiNetworkEditTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(WifiNetworkEditTest)
