add_executable(BoundedTextTest
  BoundedTextTest.cpp
)

target_include_directories(BoundedTextTest PRIVATE
  ${REPO_ROOT}/src/network
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/test/epub_pipeline  # last: only for its esp_heap_caps.h stub (HeapFit.h)
)

target_link_libraries(BoundedTextTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(BoundedTextTest)
