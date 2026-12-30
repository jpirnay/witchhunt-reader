add_executable(ScreenMemoryTest
  ScreenMemoryTest.cpp
  ${REPO_ROOT}/src/activities/ScreenMemory.cpp
)

target_include_directories(ScreenMemoryTest PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}
  ${REPO_ROOT}/src
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/test/shims
  ${REPO_ROOT}/test/epub_pipeline  # last: only for its esp_heap_caps.h stub
)

target_link_libraries(ScreenMemoryTest PRIVATE
  GTest::gtest_main
)

gtest_discover_tests(ScreenMemoryTest)
