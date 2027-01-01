add_executable(ServerScreenLayoutTest
  ServerScreenLayoutTest.cpp
)

target_include_directories(ServerScreenLayoutTest PRIVATE
  ${REPO_ROOT}/src
  ${REPO_ROOT}/lib/I18n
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
