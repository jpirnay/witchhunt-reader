set(MD_HTML_SOURCES
  ${REPO_ROOT}/lib/Md/MdHtmlWriter.cpp
  ${REPO_ROOT}/lib/Md/MdInline.cpp
  ${REPO_ROOT}/lib/Md/MdLine.cpp
  ${REPO_ROOT}/lib/Md/MdScan.cpp
  ${REPO_ROOT}/lib/Txt/HtmlOut.cpp
  ${REPO_ROOT}/lib/Txt/ScriptCount.cpp
  ${REPO_ROOT}/lib/Txt/TxtHeading.cpp
  ${REPO_ROOT}/lib/Utf8/Utf8.cpp
)

set(MD_HTML_INCLUDES
  ${REPO_ROOT}/test/shims
  ${REPO_ROOT}/lib/Epub
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/lib/Md
  ${REPO_ROOT}/lib/Txt
  ${REPO_ROOT}/lib/Utf8
  ${REPO_ROOT}/lib/Memory
)

add_executable(MdHtmlTest
  MdHtmlWriterTest.cpp
  MdInlineTest.cpp
  MdLineTest.cpp
  MdScanTest.cpp
  ${MD_HTML_SOURCES}
)
target_include_directories(MdHtmlTest PRIVATE ${MD_HTML_INCLUDES})
target_link_libraries(MdHtmlTest PRIVATE
  crosspoint_test_common
  SaxParser
  GTest::gtest_main
)
gtest_discover_tests(MdHtmlTest)

# What the scan makes of a Markdown file, for trying the rules on real ones: md_scan_dump <file.md> [folder for the HTML]
add_executable(md_scan_dump
  MdScanMain.cpp
  ${MD_HTML_SOURCES}
)
target_include_directories(md_scan_dump PRIVATE ${MD_HTML_INCLUDES})
target_link_libraries(md_scan_dump PRIVATE crosspoint_test_common)
