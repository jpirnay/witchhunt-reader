add_executable(JpegDecoderTest
  JpegDecoderTest.cpp
  ProgressiveJpegTest.cpp
  Stubs.cpp
  ${REPO_ROOT}/lib/ProgressiveJpeg/ProgressiveJpeg.cpp
  ${REPO_ROOT}/lib/JpegToBmpConverter/JpegToBmpConverter.cpp
  ${REPO_ROOT}/lib/GfxRenderer/BitmapHelpers.cpp
  ${REPO_ROOT}/lib/CooperativeAbort/CooperativeAbort.cpp
  ${REPO_ROOT}/lib/TJpgDec/src/tjpgd.c
)

target_include_directories(JpegDecoderTest PRIVATE
  # Our directory first: provides the HalDisplay.h (+ ESP) stub.
  ${CMAKE_CURRENT_SOURCE_DIR}
  # Real stdio-backed FsFile (shadows test/shims/HalStorage.h).
  ${REPO_ROOT}/test/zip_entry_reader
  # Arduino shims: Print.h, HardwareSerial.h, WString.h.
  ${REPO_ROOT}/test/shims
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/lib/GfxRenderer
  # BufferedPrint.h
  ${REPO_ROOT}/lib/Serialization
  ${REPO_ROOT}/lib/JpegToBmpConverter
  ${REPO_ROOT}/lib/ProgressiveJpeg
  ${REPO_ROOT}/lib/CooperativeAbort
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/lib/TJpgDec/src
  ${REPO_ROOT}/lib
)

target_compile_definitions(JpegDecoderTest PRIVATE
  FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
)

target_link_libraries(JpegDecoderTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(JpegDecoderTest)

# A resumed progressive checkpoint, white box: ProgressiveCheckpointTest.cpp compiles ProgressiveJpeg.cpp
# itself to name the session's fields, so this target does not take it again. Its byte sweep counts on
# AddressSanitizer to see a write past the workspace, so the target runs under ASan + UBSan where they link
# (CI's Linux GCC), and under trapping UBSan where only that does (MinGW), as ttf_rasterizer does.
add_executable(ProgressiveCheckpointTest ProgressiveCheckpointTest.cpp)
target_include_directories(ProgressiveCheckpointTest PRIVATE
  ${REPO_ROOT}/test/zip_entry_reader
  ${REPO_ROOT}/test/shims
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/lib/ProgressiveJpeg
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/lib
)
target_compile_definitions(ProgressiveCheckpointTest PRIVATE FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
target_link_libraries(ProgressiveCheckpointTest PRIVATE crosspoint_test_common GTest::gtest_main)

include(CheckCXXSourceCompiles)
set(CMAKE_REQUIRED_FLAGS "-fsanitize=address,undefined")
set(CMAKE_REQUIRED_LINK_OPTIONS -fsanitize=address,undefined)
check_cxx_source_compiles("int main() { return 0; }" PJ_CKPT_HAVE_ASAN)
set(CMAKE_REQUIRED_FLAGS "-fsanitize=undefined -fsanitize-undefined-trap-on-error")
set(CMAKE_REQUIRED_LINK_OPTIONS -fsanitize=undefined -fsanitize-undefined-trap-on-error)
check_cxx_source_compiles("int main() { return 0; }" PJ_CKPT_HAVE_UBSAN_TRAP)
unset(CMAKE_REQUIRED_FLAGS)
unset(CMAKE_REQUIRED_LINK_OPTIONS)
if(PJ_CKPT_HAVE_ASAN)
  set(PJ_CKPT_SANITIZERS -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
elseif(PJ_CKPT_HAVE_UBSAN_TRAP)
  set(PJ_CKPT_SANITIZERS -fsanitize=undefined -fsanitize-undefined-trap-on-error)
endif()
target_compile_options(ProgressiveCheckpointTest PRIVATE ${PJ_CKPT_SANITIZERS})
target_link_options(ProgressiveCheckpointTest PRIVATE ${PJ_CKPT_SANITIZERS})
message(STATUS "ProgressiveCheckpointTest sanitizers: ${PJ_CKPT_SANITIZERS}")

gtest_discover_tests(ProgressiveCheckpointTest DISCOVERY_TIMEOUT 60)
