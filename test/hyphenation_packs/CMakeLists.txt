# src/HyphenationPacks.cpp on a board without PSRAM, as the X3 and X4 build it: the flash store over a simulated area
# (test/flash_area's SimFlashArea.cpp for lib/hal/FlashArea.cpp, glyph_store's SimNorFlash), the registry with every
# language but English served as a pack, and this directory's HalStorage.h for the card (a host folder). Without
# HYPHENATION_ALL_BUILTIN, as the firmware builds it.
get_directory_property(HYPH_PACKS_DEFS COMPILE_DEFINITIONS)
list(REMOVE_ITEM HYPH_PACKS_DEFS HYPHENATION_ALL_BUILTIN)
set_directory_properties(PROPERTIES COMPILE_DEFINITIONS "${HYPH_PACKS_DEFS}")

add_executable(HyphenationPacksTest
  HyphenationPacksTest.cpp
  ${REPO_ROOT}/src/HyphenationPacks.cpp
  ${REPO_ROOT}/src/LanguageNames.cpp
  ${REPO_ROOT}/test/flash_area/SimFlashArea.cpp
  ${REPO_ROOT}/lib/hal/FlashAreaRegion.cpp
  ${REPO_ROOT}/lib/hal/FlashFontPartition.cpp
  ${REPO_ROOT}/lib/Epub/Epub/hyphenation/HyphenationPack.cpp
  ${REPO_ROOT}/lib/Epub/Epub/hyphenation/HyphenationStore.cpp
  ${REPO_ROOT}/lib/Epub/Epub/hyphenation/Hyphenator.cpp
  ${REPO_ROOT}/lib/Epub/Epub/hyphenation/LanguageRegistry.cpp
  ${REPO_ROOT}/lib/Epub/Epub/hyphenation/LiangHyphenation.cpp
  ${REPO_ROOT}/lib/Epub/Epub/hyphenation/HyphenationCommon.cpp
  ${REPO_ROOT}/lib/FsHelpers/FileReplace.cpp
  ${REPO_ROOT}/lib/Utf8/Utf8.cpp
)
# This directory first: its HalStorage.h stands in for the shims' one. flash_lang_partition: sdkconfig.h (no PSRAM)
# and the ROM CRC.
target_include_directories(HyphenationPacksTest PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}
  ${REPO_ROOT}/test/flash_area
  ${REPO_ROOT}/test/flash_lang_partition
  ${REPO_ROOT}/test/glyph_store
  ${REPO_ROOT}/test/shims
  ${REPO_ROOT}/src
  ${REPO_ROOT}/lib/hal
  ${REPO_ROOT}/lib/FsHelpers
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/lib/Epub
  ${REPO_ROOT}/lib/Epub/Epub/hyphenation
  ${REPO_ROOT}/lib/Utf8
)
target_compile_definitions(HyphenationPacksTest PRIVATE
  HYPHENATION_RESOURCES_DIR="${REPO_ROOT}/test/hyphenation_eval/resources"
  HYPHENATION_PACK_DIR="${REPO_ROOT}/assets/sd-fonts"
)
target_link_libraries(HyphenationPacksTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)
gtest_discover_tests(HyphenationPacksTest)
