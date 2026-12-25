add_executable(BayerDitherTest
  BayerDitherTest.cpp
  ${REPO_ROOT}/lib/GfxRenderer/BitmapHelpers.cpp
)

target_include_directories(BayerDitherTest PRIVATE
  ${REPO_ROOT}/lib/Epub/Epub/converters
  ${REPO_ROOT}/lib/GfxRenderer
  ${REPO_ROOT}/test/shims
)

target_link_libraries(BayerDitherTest PRIVATE GTest::gtest_main)

gtest_discover_tests(BayerDitherTest)
