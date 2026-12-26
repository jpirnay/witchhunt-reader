add_executable(PluginOutboxTest
  PluginOutboxTest.cpp
  ${REPO_ROOT}/lib/FsHelpers/FileReplace.cpp
  ${REPO_ROOT}/src/util/PluginOutbox.cpp
)

target_include_directories(PluginOutboxTest PRIVATE
  # In-memory HalStorage.h with FAT's case-blind names; shadows the test/shims stub.
  ${REPO_ROOT}/test/file_replace
  ${REPO_ROOT}/lib/FsHelpers
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/src
  ${REPO_ROOT}/test/shims
)

target_link_libraries(PluginOutboxTest PRIVATE
  crosspoint_test_common
  ArduinoJson
  GTest::gtest_main
)

gtest_discover_tests(PluginOutboxTest)
