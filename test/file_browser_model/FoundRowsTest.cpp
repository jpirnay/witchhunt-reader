// The rows a search found (FoundRows, FoundPaths): as many as there are, from the card, with a fixed piece in memory.
#include <FoundRows.h>
#include <HalStorage.h>
#include <gtest/gtest.h>

#include <filesystem>
#include <string>
#include <vector>

#include "test/shims/HostTempDir.h"

namespace fs = std::filesystem;

namespace {

class FoundRowsTest : public ::testing::Test {
 protected:
  void SetUp() override {
    const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
    folder = (hostTempDir() / ("found_rows_" + std::string(info->name()))).generic_string();
    fs::remove_all(folder);
    fs::create_directories(folder);
    rowsPath = folder + "/rows.dat";
    pathsPath = folder + "/paths.dat";
    startsPath = folder + "/starts.dat";
  }
  void TearDown() override {
    HalFile::failWritesFrom = -1;
    HalFile::failReadsFrom = -1;
    fs::remove_all(folder);
  }

  static std::string pathOf(const size_t i) {
    return "Author " + std::to_string(i / 7) + "/A Title Of Ordinary Length " + std::to_string(i) + ".epub";
  }

  std::string folder;
  std::string rowsPath;
  std::string pathsPath;
  std::string startsPath;
};

std::vector<uint32_t> all(FoundRows& rows) {
  std::vector<uint32_t> out;
  for (size_t i = 0; i < rows.size(); ++i) out.push_back(rows.at(i));
  return out;
}

}  // namespace

// Most searches find little: they cost the card nothing.
TEST_F(FoundRowsTest, AShortListStaysInMemory) {
  FoundRows rows(rowsPath.c_str());
  for (uint32_t i = 0; i < FoundRows::kHeld; ++i) rows.add(i * 3);
  rows.finish();

  EXPECT_FALSE(fs::exists(rowsPath));
  ASSERT_EQ(rows.size(), FoundRows::kHeld);
  for (uint32_t i = 0; i < FoundRows::kHeld; ++i) EXPECT_EQ(rows.at(i), i * 3);
  EXPECT_EQ(rows.at(FoundRows::kHeld), FoundRows::kNone);
  EXPECT_FALSE(rows.cut());
}

TEST_F(FoundRowsTest, ALongListIsReadBackInAnyOrder) {
  constexpr uint32_t kCount = 10007;
  FoundRows rows(rowsPath.c_str());
  for (uint32_t i = 0; i < kCount; ++i) rows.add(i * 3);
  rows.finish();

  ASSERT_EQ(rows.size(), kCount);
  EXPECT_FALSE(rows.cut());
  for (uint32_t i = 0; i < kCount; ++i) ASSERT_EQ(rows.at(i), i * 3);
  for (uint32_t i = kCount; i-- > 0;) ASSERT_EQ(rows.at(i), i * 3);
  for (uint32_t i = 0; i < kCount; ++i) {
    const uint32_t row = (i * 7919u) % kCount;
    ASSERT_EQ(rows.at(row), row * 3);
  }
  EXPECT_EQ(rows.at(kCount), FoundRows::kNone);
}

TEST_F(FoundRowsTest, ARowIsTakenOutOfAShortAndOfALongList) {
  for (const uint32_t count : {5u, 64u, 65u, 1000u}) {
    for (const uint32_t gone : {0u, 3u, count - 1}) {
      FoundRows rows(rowsPath.c_str());
      std::vector<uint32_t> expected;
      for (uint32_t i = 0; i < count; ++i) {
        rows.add(i);
        if (i != gone) expected.push_back(i);
      }
      rows.finish();
      rows.erase(gone);
      EXPECT_EQ(all(rows), expected) << count << " without " << gone;
      rows.erase(count);  // no such row
      EXPECT_EQ(rows.size(), count - 1);
    }
  }
}

TEST_F(FoundRowsTest, ARowIsChangedInAShortAndInALongList) {
  for (const uint32_t count : {5u, 1000u}) {
    FoundRows rows(rowsPath.c_str());
    for (uint32_t i = 0; i < count; ++i) rows.add(i);
    rows.finish();
    rows.set(2, 77777);  // in the piece on hand after the next line, or not
    (void)rows.at(count - 1);
    rows.set(count - 1, 88888);
    EXPECT_EQ(rows.at(2), 77777u);
    EXPECT_EQ(rows.at(count - 1), 88888u);
    EXPECT_EQ(rows.at(1), 1u);
    EXPECT_EQ(rows.size(), count);
  }
}

// A full card: what it did take is listed, and the list says that it ends early.
TEST_F(FoundRowsTest, AFullCardEndsTheListWhereItStopped) {
  constexpr size_t kPiece = FoundRows::kHeld * sizeof(uint32_t);
  HalFile::failWritesFrom = static_cast<long>(3 * kPiece + 10);
  FoundRows rows(rowsPath.c_str());
  for (uint32_t i = 0; i < 1000; ++i) rows.add(i);
  rows.finish();

  EXPECT_TRUE(rows.cut());
  ASSERT_EQ(rows.size(), 3 * FoundRows::kHeld);
  for (uint32_t i = 0; i < rows.size(); ++i) EXPECT_EQ(rows.at(i), i);
}

TEST_F(FoundRowsTest, ACardThatTakesNothingLeavesTheFirstRows) {
  HalFile::failWritesFrom = 0;
  FoundRows rows(rowsPath.c_str());
  for (uint32_t i = 0; i < 1000; ++i) rows.add(i);
  rows.finish();

  EXPECT_TRUE(rows.cut());
  ASSERT_EQ(rows.size(), FoundRows::kHeld);
  for (uint32_t i = 0; i < rows.size(); ++i) EXPECT_EQ(rows.at(i), i);
}

TEST_F(FoundRowsTest, ClearingRemovesTheFileAndTheNextListStartsAnew) {
  FoundRows rows(rowsPath.c_str());
  for (uint32_t i = 0; i < 1000; ++i) rows.add(i);
  rows.finish();
  ASSERT_TRUE(fs::exists(rowsPath));

  rows.clear();
  EXPECT_FALSE(fs::exists(rowsPath));
  EXPECT_EQ(rows.size(), 0u);

  for (uint32_t i = 0; i < 100; ++i) rows.add(i + 5);
  rows.finish();
  ASSERT_EQ(rows.size(), 100u);
  EXPECT_EQ(rows.at(0), 5u);
  EXPECT_EQ(rows.at(99), 104u);
}

TEST_F(FoundRowsTest, ARowTheCardDoesNotGiveIsNoRow) {
  FoundRows rows(rowsPath.c_str());
  for (uint32_t i = 0; i < 1000; ++i) rows.add(i);
  rows.finish();
  EXPECT_EQ(rows.at(0), 0u);

  HalFile::failReadsFrom = 0;
  EXPECT_EQ(rows.at(500), FoundRows::kNone);
  HalFile::failReadsFrom = -1;
  EXPECT_EQ(rows.at(500), 500u) << "readable again";
}

TEST_F(FoundRowsTest, PathsAreReadBackAndFound) {
  constexpr size_t kCount = 3000;
  FoundPaths paths(pathsPath.c_str(), startsPath.c_str());
  for (size_t i = 0; i < kCount; ++i) paths.add(pathOf(i));
  paths.finish();

  ASSERT_EQ(paths.size(), kCount);
  EXPECT_FALSE(paths.cut());
  for (size_t i = 0; i < kCount; ++i) ASSERT_EQ(paths.at(i), pathOf(i));
  EXPECT_EQ(paths.at(kCount), "");
  EXPECT_EQ(paths.find(pathOf(0)), 0u);
  EXPECT_EQ(paths.find(pathOf(kCount - 1)), kCount - 1);
  EXPECT_EQ(paths.find("Author 1/none.epub"), kCount);
  EXPECT_EQ(paths.find(pathOf(5) + "x"), kCount);
}

// Longer than any piece it is written or compared in.
TEST_F(FoundRowsTest, ALongPathIsReadBackWhole) {
  std::string deep;
  for (int level = 0; level < 9; ++level) deep += std::string(250, static_cast<char>('a' + level)) + "/";
  std::string other = deep;
  other.back() = 'x';
  FoundPaths paths(pathsPath.c_str(), startsPath.c_str());
  paths.add("short");
  paths.add(deep);
  paths.add(other);
  paths.finish();
  EXPECT_EQ(paths.at(1), deep);
  EXPECT_EQ(paths.at(2), other);
  EXPECT_EQ(paths.find(other), 2u);
}

TEST_F(FoundRowsTest, APathIsChangedAndTakenOut) {
  FoundPaths paths(pathsPath.c_str(), startsPath.c_str());
  for (size_t i = 0; i < 500; ++i) paths.add(pathOf(i));
  paths.finish();

  paths.replace(300, "Read/a longer path than the one it had, in another folder altogether.epub");
  paths.erase(10);

  ASSERT_EQ(paths.size(), 499u);
  EXPECT_EQ(paths.at(9), pathOf(9));
  EXPECT_EQ(paths.at(10), pathOf(11));
  EXPECT_EQ(paths.at(299), "Read/a longer path than the one it had, in another folder altogether.epub");
  EXPECT_EQ(paths.at(300), pathOf(301));
  EXPECT_EQ(paths.at(498), pathOf(499));
  EXPECT_EQ(paths.find(pathOf(300)), 499u);
}

// The paths and where they start are two files, and a full card may cut either: a row without its path is not listed.
TEST_F(FoundRowsTest, AFullCardLeavesOnlyWholePaths) {
  for (const long room : {0L, 100L, 5000L, 20000L}) {
    HalFile::failWritesFrom = room;
    FoundPaths paths(pathsPath.c_str(), startsPath.c_str());
    for (size_t i = 0; i < 2000; ++i) paths.add(pathOf(i));
    paths.finish();

    EXPECT_TRUE(paths.cut()) << room;
    EXPECT_LT(paths.size(), 2000u);
    if (room >= 5000) EXPECT_GT(paths.size(), 50u);
    for (size_t i = 0; i < paths.size(); ++i) ASSERT_EQ(paths.at(i), pathOf(i)) << room;
  }
}

// Pulled out during the search: the card neither takes nor gives anything. Each row found was tried, one after the
// other, however many there were.
TEST_F(FoundRowsTest, ACardThatIsGoneIsNotAskedForEachPath) {
  constexpr size_t kCount = 5000;
  FoundPaths paths(pathsPath.c_str(), startsPath.c_str());
  for (size_t i = 0; i < kCount; ++i) paths.add(pathOf(i));
  HalFile::failWritesFrom = 0;
  HalFile::failReadsFrom = 0;
  size_t before = HalFile::calls;
  paths.finish();
  EXPECT_LT(HalFile::calls - before, 100u);
  EXPECT_TRUE(paths.cut());
  EXPECT_EQ(paths.size(), 0u) << "none of them can be read";
}

TEST_F(FoundRowsTest, APathIsNotLookedForOnACardThatIsGone) {
  FoundPaths paths(pathsPath.c_str(), startsPath.c_str());
  for (size_t i = 0; i < 5000; ++i) paths.add(pathOf(i));
  paths.finish();
  HalFile::failReadsFrom = 0;
  const size_t before = HalFile::calls;
  EXPECT_EQ(paths.find(pathOf(4999)), paths.size());
  EXPECT_LT(HalFile::calls - before, 100u);
}

TEST_F(FoundRowsTest, ClearingPathsRemovesBothFiles) {
  FoundPaths paths(pathsPath.c_str(), startsPath.c_str());
  for (size_t i = 0; i < 500; ++i) paths.add(pathOf(i));
  paths.finish();
  ASSERT_TRUE(fs::exists(pathsPath));

  paths.clear();

  EXPECT_FALSE(fs::exists(pathsPath));
  EXPECT_FALSE(fs::exists(startsPath));
  EXPECT_EQ(paths.size(), 0u);
  EXPECT_EQ(paths.at(0), "");
}
