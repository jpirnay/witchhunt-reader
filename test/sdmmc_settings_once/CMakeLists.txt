# The SDMMC settings ESP-IDF 6 writes before every command (src/platform/SdmmcSettingsOnce.cpp), here with a driver that counts.
add_executable(SdmmcSettingsOnceTest
  SdmmcSettingsOnceTest.cpp
  ${REPO_ROOT}/src/platform/SdmmcSettingsOnce.cpp
)

target_include_directories(SdmmcSettingsOnceTest PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/stubs
)

target_link_libraries(SdmmcSettingsOnceTest PRIVATE
  GTest::gtest_main
)

gtest_discover_tests(SdmmcSettingsOnceTest)
