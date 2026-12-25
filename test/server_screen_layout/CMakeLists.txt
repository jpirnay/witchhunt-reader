add_executable(ServerScreenLayoutTest
  ServerScreenLayoutTest.cpp
)

# I18nKeys.h is generated into the build tree (see test/CMakeLists.txt): the real
# lib/I18n/I18n.h includes it, and it does not exist in a clean checkout.
add_dependencies(ServerScreenLayoutTest i18n_generated)

target_include_directories(ServerScreenLayoutTest PRIVATE
  ${REPO_ROOT}/src
  ${REPO_ROOT}/lib/I18n
  ${I18N_GENERATED_DIR}
  ${REPO_ROOT}/lib
  # Epub/ProgressPpb.h, the status bar's progress type.
  ${REPO_ROOT}/lib/Epub
  # I18n.h stub, and the stdio-backed HalStorage CrossPointSettings.h pulls in.
  ${REPO_ROOT}/test/epub_pipeline
  ${REPO_ROOT}/test/zip_entry_reader
  ${REPO_ROOT}/test/shims
)

target_link_libraries(ServerScreenLayoutTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(ServerScreenLayoutTest)
