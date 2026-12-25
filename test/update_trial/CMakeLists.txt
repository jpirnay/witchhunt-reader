# An update on trial (src/UpdateTrial.cpp) and the boot record it lives in (src/network/OtaBootSwitch.cpp), over an
# in-memory record and a model of ESP-IDF's bootloader. This directory's ESP-IDF headers come first on the include path;
# esp_rom_crc.h is flash_lang_partition's.
add_executable(UpdateTrialTest
  UpdateTrialTest.cpp
  BootModel.cpp
  ${REPO_ROOT}/src/UpdateTrial.cpp
  ${REPO_ROOT}/src/network/OtaBootSwitch.cpp
)
target_include_directories(UpdateTrialTest PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}
  ${REPO_ROOT}/test/flash_lang_partition
  ${REPO_ROOT}/test/shims
  ${REPO_ROOT}/src
  ${REPO_ROOT}/lib/Logging
)
target_link_libraries(UpdateTrialTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)
gtest_discover_tests(UpdateTrialTest)
