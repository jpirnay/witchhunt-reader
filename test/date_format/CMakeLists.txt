# Dates in each language's own order (src/components/DateFormat.h), over every translation's strings.
add_executable(DateFormatTest
  DateFormatTest.cpp
  ${REPO_ROOT}/src/components/DateFormat.cpp
)

target_include_directories(DateFormatTest PRIVATE
  ${REPO_ROOT}/src
)

target_compile_definitions(DateFormatTest PRIVATE TRANSLATIONS_DIR="${REPO_ROOT}/lib/I18n/translations")

target_link_libraries(DateFormatTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(DateFormatTest)
