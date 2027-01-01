add_executable(HomeBookOptionsTest
  HomeBookOptionsTest.cpp
  ${REPO_ROOT}/src/activities/home/FileMenuRows.cpp
  ${REPO_ROOT}/lib/FsHelpers/FsHelpers.cpp
  ${REPO_ROOT}/lib/FsHelpers/NaturalSort.cpp
  ${REPO_ROOT}/lib/Utf8/Utf8.cpp
)

# FileMenuRows.h names StrIds, so it needs the generated I18nKeys.h; nothing here translates.
add_dependencies(HomeBookOptionsTest i18n_generated)

target_include_directories(HomeBookOptionsTest PRIVATE
  ${REPO_ROOT}/src
  ${REPO_ROOT}/lib/I18n
  ${I18N_GENERATED_DIR}
  ${REPO_ROOT}/lib/FsHelpers
  ${REPO_ROOT}/lib/GfxRenderer
  ${REPO_ROOT}/lib/Utf8
  # I18n.h stub.
  ${REPO_ROOT}/test/epub_pipeline
  ${REPO_ROOT}/test/shims
)

target_link_libraries(HomeBookOptionsTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(HomeBookOptionsTest)
