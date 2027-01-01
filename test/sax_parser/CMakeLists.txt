add_executable(SaxParserTest
  SaxParserTest.cpp
  MarkupErrorTest.cpp
)

target_include_directories(SaxParserTest PRIVATE
  ${REPO_ROOT}/test/shims
)

target_link_libraries(SaxParserTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
  SaxParser
)

# The Moby-Dick chapters, NCX and OPF that the plain-run tests feed every way.
target_compile_definitions(SaxParserTest PRIVATE SAX_FIXTURE_DIR="${REPO_ROOT}/test/fixtures/moby-dick")

gtest_discover_tests(SaxParserTest)
