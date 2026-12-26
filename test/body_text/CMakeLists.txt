# The texts screens write into their own body (src/components/themes/BodyText.h), taken from the sources and measured
# in every translation, at each kind of board's size, in the built-in UI faces.
add_executable(BodyTextTest
  BodyTextTest.cpp
)

target_include_directories(BodyTextTest PRIVATE
  ${REPO_ROOT}/src
  ${REPO_ROOT}/lib/GfxRenderer
)

target_compile_definitions(BodyTextTest PRIVATE SRC_DIR="${REPO_ROOT}/src")

target_link_libraries(BodyTextTest PRIVATE
  ui_faces
  GTest::gtest_main
)

gtest_discover_tests(BodyTextTest)
