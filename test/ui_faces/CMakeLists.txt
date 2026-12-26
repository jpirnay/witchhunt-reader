# Not a test: the built-in UI faces and the translations, for the tests that ask whether a text fits. The faces' tables
# take a minute to compile, so they are here once.
add_library(ui_faces STATIC
  UiFaces.cpp
  ${REPO_ROOT}/lib/EpdFont/EpdFont.cpp
  ${BIDI_MARK_SOURCES}
  ${REPO_ROOT}/lib/EpdFont/GlyphFallback.cpp
  ${REPO_ROOT}/lib/Utf8/Utf8.cpp
  ${REPO_ROOT}/lib/Epub/Epub/CjkLineBreak.cpp
  ${REPO_ROOT}/lib/Epub/Epub/hyphenation/HyphenationCommon.cpp
)

target_include_directories(ui_faces PUBLIC
  ${REPO_ROOT}/test
  ${BIDI_MARK_INCLUDES}
  ${REPO_ROOT}/lib/EpdFont
  ${REPO_ROOT}/lib/Utf8
  ${REPO_ROOT}/lib/Epub
  ${REPO_ROOT}/lib/GfxRenderer
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/test/shims
)

target_compile_definitions(ui_faces PRIVATE TRANSLATIONS_DIR="${REPO_ROOT}/lib/I18n/translations")

target_link_libraries(ui_faces PUBLIC crosspoint_test_common)
