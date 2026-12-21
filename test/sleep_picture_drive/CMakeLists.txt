add_executable(SleepPictureDriveTest
  SleepPictureDriveTest.cpp
  ${REPO_ROOT}/src/activities/boot_sleep/SleepPictureDrive.cpp
)

target_include_directories(SleepPictureDriveTest PRIVATE
  # HalDisplay.h, and file_replace's in-memory HalStorage.h; both shadow test/shims.
  ${CMAKE_CURRENT_SOURCE_DIR}
  ${REPO_ROOT}/test/file_replace
  ${REPO_ROOT}/src/activities/boot_sleep
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/test/shims
)

target_link_libraries(SleepPictureDriveTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(SleepPictureDriveTest)
