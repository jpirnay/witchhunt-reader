// Where the catalog browser's scratch files are, and that none stays behind.
#include <gtest/gtest.h>

#include <string>

#include "HalStorage.h"
#include "util/OpdsEntryList.h"
#include "util/OpdsScratch.h"
#include "util/OpdsWayBack.h"

namespace {

class OpdsScratchTest : public testing::Test {
 protected:
  void SetUp() override { Storage.reset(); }
  void TearDown() override { Storage.reset(); }
};

}  // namespace

// A write anywhere else counts as a change to the card's content, and the library is indexed again.
TEST_F(OpdsScratchTest, EveryScratchFileIsInTheCacheFolder) {
  OpdsScratch::prepare();
  OpdsEntryList list;
  ASSERT_TRUE(list.begin());
  list.add(OpdsEntry{});
  OpdsWayBack way;
  ASSERT_TRUE(way.push(""));
  for (const auto& [key, entry] : Storage.entries) {
    EXPECT_EQ(entry.name.rfind("/.crosspoint/opds_0/", 0), 0u) << entry.name;
  }
  for (const char* path : {OpdsScratch::kCoverJpg, OpdsScratch::kCoverBmp}) {
    EXPECT_EQ(std::string(path).rfind("/.crosspoint/opds_0/", 0), 0u) << path;
  }
}

TEST_F(OpdsScratchTest, AFormerSessionsFilesGo) {
  Storage.putFolder(OpdsScratch::kFolder);
  for (const char* path : OpdsScratch::kFiles) Storage.put(path, "left by a power cut");
  Storage.put("/book.epub", "a book");
  OpdsScratch::prepare();
  for (const char* path : OpdsScratch::kFiles) EXPECT_FALSE(Storage.exists(path)) << path;
  EXPECT_TRUE(Storage.exists("/book.epub"));
}

// Up to 2.60 they lay at the card's root. Looked for once: until the folder is there.
TEST_F(OpdsScratchTest, TheOldOnesAtTheRootGo) {
  const char* const old[] = {"/.tmp_opds_cache.dat", "/.tmp_opds_cover.jpg", "/.tmp_opds_cover.bmp"};
  for (const char* path : old) Storage.put(path, "left by a power cut");
  OpdsScratch::prepare();
  for (const char* path : old) EXPECT_FALSE(Storage.exists(path)) << path;
}
