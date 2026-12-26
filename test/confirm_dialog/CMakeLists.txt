# Every question the firmware asks and its answers, in every translation, drawn by ConfirmDialog at each kind of
# board's size, measured in the built-in UI faces.
add_executable(ConfirmDialogTest
  ConfirmDialogTest.cpp
  ${REPO_ROOT}/freeink-sdk/libs/ui/FreeInkUI/src/FreeInkUI.cpp
)

target_include_directories(ConfirmDialogTest PRIVATE
  ${REPO_ROOT}/src
  ${REPO_ROOT}/freeink-sdk/libs/ui/FreeInkUI/include
)

target_link_libraries(ConfirmDialogTest PRIVATE
  ui_faces
  GTest::gtest_main
)

gtest_discover_tests(ConfirmDialogTest)
