# The rows of the settings lists, label beside value, measured in every translation in the built-in UI faces.
add_executable(ListLabelsTest
  ListLabelsTest.cpp
  ${REPO_ROOT}/src/util/ListGrammar.cpp
  ${REPO_ROOT}/freeink-sdk/libs/ui/FreeInkUI/src/FreeInkUI.cpp
)

target_include_directories(ListLabelsTest PRIVATE
  ${REPO_ROOT}/src
  ${REPO_ROOT}/lib/GfxRenderer
  ${REPO_ROOT}/freeink-sdk/libs/ui/FreeInkUI/include
  ${REPO_ROOT}/freeink-sdk/libs/assets/Icons/include
)

target_compile_definitions(ListLabelsTest PRIVATE SRC_DIR="${REPO_ROOT}/src")

target_link_libraries(ListLabelsTest PRIVATE
  ui_faces
  GTest::gtest_main
)

gtest_discover_tests(ListLabelsTest)
