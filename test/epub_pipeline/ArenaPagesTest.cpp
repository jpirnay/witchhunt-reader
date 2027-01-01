// A device builds a chapter in a lent arena: there the room for a line is asked before the line is made (ParsedText's
// before-line hook), from what it will be. A build on the heap asks the finished line. Both have to end their pages at
// the same lines, or the goldens, which are heap builds at one page size, pin pages no device makes. The books below
// have lines of small words alone, and at these heights such a line is the last one a page has room for.
#include <gtest/gtest.h>
#include <unistd.h>

#include <filesystem>
#include <sstream>
#include <string>

#include "PipelineRunner.h"

namespace fs = std::filesystem;

namespace {

std::string pagesOf(const std::string& book, const fs::path& cache, const int height, const size_t arenaBytes) {
  pipeline_harness::Profile profile;
  profile.viewportWidth = 150;
  profile.viewportHeight = static_cast<uint16_t>(height);
  profile.lentArenaBytes = arenaBytes;
  fs::remove_all(cache);
  std::ostringstream dump;
  EXPECT_TRUE(pipeline_harness::runAndDump(std::string(CORPUS_DIR) + "/" + book, cache.string(), profile, dump));
  // The chapters and their pages, without what the build took of the memory it was given.
  std::istringstream in(dump.str());
  std::string pages;
  for (std::string line; std::getline(in, line);) {
    if (line.starts_with(" ") || line.starts_with("SPINE ")) pages += line + "\n";
  }
  return pages;
}

TEST(ArenaPages, EndWhereThoseOfAHeapBuildDo) {
  const fs::path cache = fs::temp_directory_path() / ("arena_pages_" + std::to_string(getpid()));
  for (const char* book : {"test_font_sizes.epub", "test_link_supersub.epub", "test_nested_stacks.epub"}) {
    for (const int height : {214, 228, 242, 256, 270, 298, 305, 319, 326}) {
      const std::string heap = pagesOf(book, cache, height, 0);
      EXPECT_FALSE(heap.empty());
      EXPECT_TRUE(heap == pagesOf(book, cache, height, 52272)) << book << " at a page height of " << height;
    }
  }
  fs::remove_all(cache);
}

}  // namespace
