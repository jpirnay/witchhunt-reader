add_executable(LineIndexTest
  LineIndexHeaderTest.cpp
  MdHeadingScanTest.cpp
  MdHeadingRecordsTest.cpp
  ${REPO_ROOT}/lib/Md/MdHeadingScan.cpp
  ${REPO_ROOT}/lib/Md/MdParser.cpp
)

target_include_directories(LineIndexTest PRIVATE
  ${REPO_ROOT}/lib/Md
  ${REPO_ROOT}/lib/EpdFont
  ${REPO_ROOT}/src/activities/reader
  ${REPO_ROOT}/lib/Serialization
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/test/shims
)

target_link_libraries(LineIndexTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(LineIndexTest)
