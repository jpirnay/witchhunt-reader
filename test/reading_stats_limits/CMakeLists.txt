# The I18n stub below links the generated English blob; see test/timezone/CMakeLists.txt for why
# the GENERATED property has to be set again in this directory.
set_source_files_properties(${I18N_GENERATED_STRINGS} PROPERTIES GENERATED TRUE)

add_executable(ReadingStatsLimitsTest
  ReadingStatsLimitsTest.cpp
  ${I18N_GENERATED_STRINGS}
)

add_dependencies(ReadingStatsLimitsTest i18n_generated)

target_include_directories(ReadingStatsLimitsTest PRIVATE
  ${REPO_ROOT}/src
  ${REPO_ROOT}/lib/I18n
  ${I18N_GENERATED_DIR}
  ${REPO_ROOT}/lib
  # I18n.h stub, and the stdio-backed HalStorage CrossPointSettings.h pulls in.
  ${REPO_ROOT}/test/epub_pipeline
  ${REPO_ROOT}/test/zip_entry_reader
  ${REPO_ROOT}/test/shims
)

target_link_libraries(ReadingStatsLimitsTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(ReadingStatsLimitsTest)
