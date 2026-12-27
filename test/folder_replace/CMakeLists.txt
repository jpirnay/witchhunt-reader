# FolderReplace (a folder in the place of another) and PluginLocations (a plugin's update, and the list of plugins)
# over an in-memory card with folders.
add_executable(FolderReplaceTest
  FolderReplaceTest.cpp
  PluginLocationsTest.cpp
  ${REPO_ROOT}/lib/FsHelpers/FolderReplace.cpp
  ${REPO_ROOT}/lib/FsHelpers/FsHelpers.cpp
  ${REPO_ROOT}/src/util/PluginLocations.cpp
)

target_include_directories(FolderReplaceTest PRIVATE
  # The in-memory HalStorage.h with folders, ahead of the test/shims stub.
  ${REPO_ROOT}/test/webdav_handler/stubs
  ${REPO_ROOT}/src
  ${REPO_ROOT}/lib/FsHelpers
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/test/shims
)

target_link_libraries(FolderReplaceTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(FolderReplaceTest)
