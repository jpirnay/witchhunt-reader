# Which font draws a book in a script the reader's font may not draw, and which one is offered (LanguageFontChoice.h).
add_executable(LanguageFontChoiceTest
  LanguageFontChoiceTest.cpp
)

target_include_directories(LanguageFontChoiceTest PRIVATE
  ${REPO_ROOT}/src
)

target_link_libraries(LanguageFontChoiceTest PRIVATE
  GTest::gtest_main
)

gtest_discover_tests(LanguageFontChoiceTest)
