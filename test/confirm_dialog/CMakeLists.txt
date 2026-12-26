# Every question the firmware asks and its answers, in every translation, drawn by ConfirmDialog at each kind of
# board's size, measured in the built-in UI faces.
add_executable(ConfirmDialogTest
  ConfirmDialogTest.cpp
  ${REPO_ROOT}/freeink-sdk/libs/ui/FreeInkUI/src/FreeInkUI.cpp
  ${REPO_ROOT}/lib/EpdFont/EpdFont.cpp
  ${BIDI_MARK_SOURCES}
  ${REPO_ROOT}/lib/EpdFont/GlyphFallback.cpp
  ${REPO_ROOT}/lib/Utf8/Utf8.cpp
)

target_include_directories(ConfirmDialogTest PRIVATE
  ${BIDI_MARK_INCLUDES}
  ${REPO_ROOT}/src
  ${REPO_ROOT}/lib/EpdFont
  ${REPO_ROOT}/lib/Utf8
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/test/shims
  ${REPO_ROOT}/freeink-sdk/libs/ui/FreeInkUI/include
)

target_compile_definitions(ConfirmDialogTest PRIVATE TRANSLATIONS_DIR="${REPO_ROOT}/lib/I18n/translations")

target_link_libraries(ConfirmDialogTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(ConfirmDialogTest)
