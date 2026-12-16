# The page of a chapter laid out anew that a page laid out alone stands for (LayoutPreviewPages.h). Pure functions.
add_executable(LayoutPreviewPagesTest LayoutPreviewPagesTest.cpp)

target_include_directories(LayoutPreviewPagesTest PRIVATE ${REPO_ROOT}/src)

target_link_libraries(LayoutPreviewPagesTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(LayoutPreviewPagesTest)
