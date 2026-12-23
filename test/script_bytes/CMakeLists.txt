add_executable(ScriptBytesTest
  ScriptBytesTest.cpp
  ${BIDI_LAYOUT_SOURCES}
  ${REPO_ROOT}/lib/Utf8/Utf8.cpp
)

target_include_directories(ScriptBytesTest PRIVATE
  ${REPO_ROOT}/test/minibidi_arabic/stubs  # no-op Logging.h (real one needs Arduino)
  ${BIDI_LAYOUT_INCLUDES}
  ${REPO_ROOT}/lib/Epub/Epub
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/lib/Utf8
  ${REPO_ROOT}/test/shims
)

target_link_libraries(ScriptBytesTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(ScriptBytesTest)
