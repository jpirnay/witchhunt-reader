# What an offer to download packs asks, and what No to it declines (src/PackOfferQuestion.h), in every translation.
add_executable(PackOfferTest
  PackOfferTest.cpp
)

target_include_directories(PackOfferTest PRIVATE
  ${REPO_ROOT}/src
)

target_link_libraries(PackOfferTest PRIVATE
  ui_faces
  GTest::gtest_main
)

gtest_discover_tests(PackOfferTest)
