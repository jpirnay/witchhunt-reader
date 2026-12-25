add_executable(SerialTransferDeviceTest
  SerialTransferDeviceTest.cpp
  ${REPO_ROOT}/test/webdav_handler/stubs/BookRelocation.cpp
  ${REPO_ROOT}/test/webdav_handler/stubs/BookSession.cpp
  ${REPO_ROOT}/src/BookCacheReset.cpp
  ${REPO_ROOT}/src/SerialTransferDevice.cpp
  ${REPO_ROOT}/lib/FsHelpers/BookCache.cpp
  ${REPO_ROOT}/lib/FsHelpers/FileReplace.cpp
  ${REPO_ROOT}/lib/FsHelpers/FileRespell.cpp
  ${REPO_ROOT}/lib/FsHelpers/FolderWalk.cpp
  ${REPO_ROOT}/lib/FsHelpers/FsHelpers.cpp
  ${REPO_ROOT}/lib/SerialTransfer/SerialTransfer/SerialTransferProtocol.cpp
)

target_include_directories(SerialTransferDeviceTest PRIVATE
  # The in-memory card of WebDAVHandlerTest and its String; they shadow the test/shims stubs of the same names.
  ${REPO_ROOT}/test/webdav_handler/stubs
  ${REPO_ROOT}/src
  ${REPO_ROOT}/lib/BookProtection
  ${REPO_ROOT}/lib/FsHelpers
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/lib/SerialTransfer
  ${REPO_ROOT}/test/shims
)

target_link_libraries(SerialTransferDeviceTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(SerialTransferDeviceTest)
