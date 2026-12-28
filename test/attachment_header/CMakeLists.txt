add_executable(AttachmentHeaderTest
  AttachmentHeaderTest.cpp
)

target_include_directories(AttachmentHeaderTest PRIVATE
  ${REPO_ROOT}/src/network
  ${REPO_ROOT}/test/shims
)

target_link_libraries(AttachmentHeaderTest PRIVATE
  GTest::gtest_main
)

gtest_discover_tests(AttachmentHeaderTest)
