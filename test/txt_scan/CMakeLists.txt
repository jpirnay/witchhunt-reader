set(TXT_SCAN_SOURCES
  ${REPO_ROOT}/lib/Txt/HtmlOut.cpp
  ${REPO_ROOT}/lib/Txt/ScriptCount.cpp
  ${REPO_ROOT}/lib/Txt/TxtHeading.cpp
  ${REPO_ROOT}/lib/Txt/TxtScan.cpp
  ${REPO_ROOT}/lib/Txt/TxtToHtml.cpp
  ${REPO_ROOT}/lib/Utf8/Utf8.cpp
)

add_executable(TxtScanTest
  TxtHeadingTest.cpp
  TxtScanTest.cpp
  TxtToHtmlTest.cpp
  ${TXT_SCAN_SOURCES}
)

target_include_directories(TxtScanTest PRIVATE
  ${REPO_ROOT}/test/shims
  ${REPO_ROOT}/lib/Epub
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/lib/Txt
  ${REPO_ROOT}/lib/Utf8
  ${REPO_ROOT}/lib/Memory
)

target_link_libraries(TxtScanTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(TxtScanTest)

# What the scan makes of a file, for trying the rules on real books: txt_scan_dump <file.txt> [folder for the HTML]
add_executable(txt_scan_dump
  TxtScanMain.cpp
  ${TXT_SCAN_SOURCES}
)

target_include_directories(txt_scan_dump PRIVATE
  ${REPO_ROOT}/test/shims
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/lib/Txt
  ${REPO_ROOT}/lib/Utf8
  ${REPO_ROOT}/lib/Memory
)

target_link_libraries(txt_scan_dump PRIVATE crosspoint_test_common)
