# BookRelocation on an in-memory card: what a renamed book keeps. The stores keyed by the book's path are stood in for
# in the test, their real headers and none of their code.
add_executable(BookRelocationTest
  BookRelocationTest.cpp
  ${REPO_ROOT}/src/BookRelocation.cpp
  ${REPO_ROOT}/lib/FsHelpers/BookCache.cpp
  ${REPO_ROOT}/lib/FsHelpers/FileReplace.cpp
  ${REPO_ROOT}/lib/FsHelpers/FolderWalk.cpp
  ${REPO_ROOT}/lib/FsHelpers/FsHelpers.cpp
  ${REPO_ROOT}/lib/FsHelpers/NaturalSort.cpp
  ${REPO_ROOT}/lib/FsHelpers/SidecarFiles.cpp
)

target_include_directories(BookRelocationTest PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/stubs        # the readers, of which it wants the cache folder's name
  ${REPO_ROOT}/test/webdav_handler/stubs   # the in-memory card and String
  ${REPO_ROOT}/src
  ${REPO_ROOT}/lib/CacheCipher
  ${REPO_ROOT}/lib/Epub
  ${REPO_ROOT}/lib/FsHelpers
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/lib/Serialization
  ${REPO_ROOT}/test/shims
  ${REPO_ROOT}/test/epub_pipeline          # last: only for its esp_heap_caps.h stub (HeapFit.h)
)

target_link_libraries(BookRelocationTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(BookRelocationTest)
