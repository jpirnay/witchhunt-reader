# lib/hal/HalStorage.cpp as the firmware builds it (-fno-exceptions, asserts on), over the patched
# SdFat that sdfat_alloc builds (sdfat_host) on an in-memory card. stubs/ stands in for the SDK and
# FreeRTOS headers it includes.
add_executable(HalStorageTest
  HalStorageTest.cpp
  ${REPO_ROOT}/lib/hal/HalStorage.cpp
  ${REPO_ROOT}/lib/FsHelpers/BookCache.cpp
  ${REPO_ROOT}/lib/FsHelpers/FolderWalk.cpp
  ${REPO_ROOT}/lib/FsHelpers/FsHelpers.cpp
  ${REPO_ROOT}/lib/FsHelpers/RecordFile.cpp
  ${REPO_ROOT}/src/activities/reader/UnreadPlace.cpp
)
set_source_files_properties(${REPO_ROOT}/lib/hal/HalStorage.cpp PROPERTIES COMPILE_OPTIONS "-fno-exceptions")

target_include_directories(HalStorageTest BEFORE PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/stubs
)
target_include_directories(HalStorageTest PRIVATE
  ${REPO_ROOT}/lib/FsHelpers
  ${REPO_ROOT}/lib/hal
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/src/activities/reader
  ${REPO_ROOT}/test/shims
)

# A C3 build, without USB Drive: the configuration of the X3 and X4. The asserts stay on whatever
# the build type, since what a test checks is that they hold.
target_compile_definitions(HalStorageTest PRIVATE FREEINK_MCU_C3=1 FREEINK_CAP_USB_MSC=0)
target_compile_options(HalStorageTest PRIVATE -UNDEBUG)

target_link_libraries(HalStorageTest PRIVATE
  crosspoint_test_common
  sdfat_host
  GTest::gtest_main
)

gtest_discover_tests(HalStorageTest)

# HalStorage.cpp and SdFat as a test build has them, where CMD:CARDFAULT makes reads of the card fail.
add_executable(CardReadFaultTest
  CardReadFaultTest.cpp
  ${REPO_ROOT}/lib/hal/CardReadFault.cpp
  ${REPO_ROOT}/lib/hal/HalStorage.cpp
)
target_include_directories(CardReadFaultTest BEFORE PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/stubs
)
target_include_directories(CardReadFaultTest PRIVATE
  ${REPO_ROOT}/lib/FsHelpers
  ${REPO_ROOT}/lib/hal
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/test/shims
)
target_compile_definitions(CardReadFaultTest PRIVATE FREEINK_MCU_C3=1 FREEINK_CAP_USB_MSC=0)
target_compile_options(CardReadFaultTest PRIVATE -UNDEBUG)
target_link_libraries(CardReadFaultTest PRIVATE
  crosspoint_test_common
  sdfat_test_api_host
  GTest::gtest_main
)
gtest_discover_tests(CardReadFaultTest)

# A book's cache folder over the same card: a clear cut short, and a power cut at any write while an older folder of a
# protected book is enciphered.
add_executable(BookFolderTest
  BookFolderTest.cpp
  ${REPO_ROOT}/lib/BookProtection/CacheAtRest.cpp
  ${REPO_ROOT}/lib/FsHelpers/BookCache.cpp
  ${REPO_ROOT}/lib/FsHelpers/FileReplace.cpp
  ${REPO_ROOT}/lib/FsHelpers/FsHelpers.cpp
  ${REPO_ROOT}/lib/hal/CardReadFault.cpp
  ${REPO_ROOT}/lib/hal/HalStorage.cpp
)
target_include_directories(BookFolderTest BEFORE PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/stubs
)
target_include_directories(BookFolderTest PRIVATE
  ${REPO_ROOT}/lib/BookProtection
  ${REPO_ROOT}/lib/DeviceSecret
  ${REPO_ROOT}/lib/FsHelpers
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/lib/hal
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/test/shims
)
target_compile_definitions(BookFolderTest PRIVATE FREEINK_MCU_C3=1 FREEINK_CAP_USB_MSC=0)
target_compile_options(BookFolderTest PRIVATE -UNDEBUG)
target_link_libraries(BookFolderTest PRIVATE
  crosspoint_test_common
  sdfat_test_api_host
  GTest::gtest_main
)
gtest_discover_tests(BookFolderTest)

# The sleep pictures over the same card, with reads that can be made to fail.
add_executable(SleepPicturesTest
  SleepPicturesTest.cpp
  ${REPO_ROOT}/lib/FsHelpers/FsHelpers.cpp
  ${REPO_ROOT}/lib/Utf8/Utf8.cpp
  ${REPO_ROOT}/lib/hal/CardReadFault.cpp
  ${REPO_ROOT}/lib/hal/HalStorage.cpp
  ${REPO_ROOT}/src/activities/boot_sleep/SleepPictures.cpp
  ${REPO_ROOT}/src/util/SleepBmp.cpp
)
target_include_directories(SleepPicturesTest BEFORE PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/stubs
)
target_include_directories(SleepPicturesTest PRIVATE
  ${REPO_ROOT}/lib/FsHelpers
  ${REPO_ROOT}/lib/Utf8
  ${REPO_ROOT}/lib/hal
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/src/activities/boot_sleep
  ${REPO_ROOT}/src/util
  ${REPO_ROOT}/test/shims
)
target_compile_definitions(SleepPicturesTest PRIVATE FREEINK_MCU_C3=1 FREEINK_CAP_USB_MSC=0)
target_compile_options(SleepPicturesTest PRIVATE -UNDEBUG)
target_link_libraries(SleepPicturesTest PRIVATE
  crosspoint_test_common
  sdfat_test_api_host
  GTest::gtest_main
)
gtest_discover_tests(SleepPicturesTest)
