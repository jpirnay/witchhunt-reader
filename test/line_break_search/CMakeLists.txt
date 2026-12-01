# The line-end search the TXT and Markdown readers wrap with (src/util/LineBreakSearch.h), against the backward
# search it replaced.
add_executable(LineBreakSearchTest
  LineBreakSearchTest.cpp
)

target_include_directories(LineBreakSearchTest PRIVATE
  ${REPO_ROOT}/src/util
)

target_link_libraries(LineBreakSearchTest PRIVATE
  GTest::gtest_main
)

gtest_discover_tests(LineBreakSearchTest)
