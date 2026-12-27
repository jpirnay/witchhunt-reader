add_executable(OpdsParserTest
  OpdsParserTest.cpp
  Opds2ParserTest.cpp
  OpdsFeedParserTest.cpp
  OpdsSearchTemplateTest.cpp
  OpenSearchDescriptionTest.cpp
  ${REPO_ROOT}/lib/OpdsParser/OpdsParser.cpp
  ${REPO_ROOT}/lib/OpdsParser/Opds2Parser.cpp
  ${REPO_ROOT}/lib/OpdsParser/OpdsAcquisition.cpp
  ${REPO_ROOT}/lib/OpdsParser/OpdsFeedParser.cpp
  ${REPO_ROOT}/lib/OpdsParser/OpdsStream.cpp
  ${REPO_ROOT}/lib/OpdsParser/OpdsSearchTemplate.cpp
  ${REPO_ROOT}/lib/OpdsParser/OpenSearchDescription.cpp
  ${REPO_ROOT}/lib/JsonParser/StreamingJsonParser.cpp
  ${REPO_ROOT}/lib/FsHelpers/FsHelpers.cpp
  ${REPO_ROOT}/lib/Utf8/Utf8.cpp
)

target_include_directories(OpdsParserTest PRIVATE
  ${REPO_ROOT}/test/shims
  ${REPO_ROOT}/lib/OpdsParser
  ${REPO_ROOT}/lib/JsonParser
  ${REPO_ROOT}/lib/FsHelpers
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/lib/Utf8
)

target_compile_definitions(OpdsParserTest PRIVATE
  OPDS_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
)

target_link_libraries(OpdsParserTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
  SaxParser
)

gtest_discover_tests(OpdsParserTest)
