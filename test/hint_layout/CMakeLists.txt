add_executable(HintLayoutTest
  HintLayoutTest.cpp
)

target_include_directories(HintLayoutTest PRIVATE
  ${REPO_ROOT}/src
)

target_link_libraries(HintLayoutTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(HintLayoutTest)

# The labels the screens give the bottom strip, taken from the sources and measured in every translation.
add_executable(HintLabelsTest
  HintLabelsTest.cpp
)

target_include_directories(HintLabelsTest PRIVATE
  ${REPO_ROOT}/src
  ${REPO_ROOT}/lib/GfxRenderer
)

target_compile_definitions(HintLabelsTest PRIVATE SRC_DIR="${REPO_ROOT}/src")

target_link_libraries(HintLabelsTest PRIVATE
  ui_faces
  GTest::gtest_main
)

gtest_discover_tests(HintLabelsTest)
