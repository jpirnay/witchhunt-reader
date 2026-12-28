add_executable(CoverThumbLoaderTest
  CoverThumbLoaderTest.cpp
  ${REPO_ROOT}/src/activities/home/CoverThumbLoader.cpp
  ${REPO_ROOT}/lib/CooperativeAbort/CooperativeAbort.cpp
)

target_include_directories(CoverThumbLoaderTest PRIVATE
  # The reader's cover steps, the decoders and the theme, played by the test; they stand before the real ones.
  ${CMAKE_CURRENT_SOURCE_DIR}/stubs
  ${REPO_ROOT}/src
  ${REPO_ROOT}/lib/CooperativeAbort
  ${REPO_ROOT}/lib/Epub
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/test/shims
)

target_link_libraries(CoverThumbLoaderTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(CoverThumbLoaderTest)
