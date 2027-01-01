// The book a finished one is followed by: the next of its series in its folder, else the next by name. The search
// goes in steps, so that the finished-book screen shows and answers keys while it runs.
#include <HalStorage.h>
#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>

#include "activities/home/BookDetails.h"
#include "activities/reader/NextBookSearch.h"
#include "test/shims/HostTempDir.h"

namespace fs = std::filesystem;

namespace {

// The books' own metadata, by file name, and how the search came by it.
struct Library {
  struct Volume {
    std::string series;
    std::string index;
  };
  std::map<std::string, Volume> volumes;
  std::set<std::string> recorded;    // the ones the Library has read already (details.bin)
  std::set<std::string> unreadable;  // their parse fails
  int parses = 0;

  bool fill(const std::string& path, BookDetails& out) const {
    const auto it = volumes.find(path.substr(path.find_last_of('/') + 1));
    if (it == volumes.end()) return true;
    out.series = it->second.series;
    out.seriesIndex = it->second.index;
    return true;
  }
  static std::string nameOf(const std::string& path) { return path.substr(path.find_last_of('/') + 1); }
};

class NextBookSearchTest : public ::testing::Test {
 protected:
  void SetUp() override {
    const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
    root_ = (hostTempDir() / ("next_book_search_" + std::string(info->name()))).generic_string();
    fs::remove_all(root_);
    fs::create_directories(root_);
  }
  void TearDown() override { fs::remove_all(root_); }

  void file(const std::string& name) const { std::ofstream(fs::path(root_) / name, std::ios::binary) << "x"; }
  void volume(const std::string& name, const std::string& series, const std::string& index) {
    file(name);
    library_.volumes[name] = {series, index};
  }

  NextBookSearch search(const std::string& name, const std::string& series = {}, const std::string& index = {}) {
    NextBookSearch::Details details;
    details.recorded = [](void* user, const std::string& path, uint32_t, BookDetails& out) {
      const auto& library = *static_cast<Library*>(user);
      return library.recorded.count(Library::nameOf(path)) != 0 && library.fill(path, out);
    };
    details.parse = [](void* user, const std::string& path, uint32_t, BookDetails& out) {
      auto& library = *static_cast<Library*>(user);
      ++library.parses;
      return library.unreadable.count(Library::nameOf(path)) == 0 && library.fill(path, out);
    };
    details.user = &library_;
    return NextBookSearch(root_ + "/" + name, series, index, details);
  }

  // Runs the search to its end; the file name it found.
  std::string run(NextBookSearch search) {
    steps_ = 1;
    int parses = library_.parses;
    while (search.step()) {
      ++steps_;
      EXPECT_LE(library_.parses, parses + 1) << "more than one book opened in a step";
      parses = library_.parses;
    }
    const std::string path = search.found();
    if (path.empty()) return {};
    EXPECT_EQ(path.rfind(root_ + "/", 0), 0u) << path;
    return path.substr(root_.size() + 1);
  }

  std::string root_;
  Library library_;
  int steps_ = 0;
};

TEST_F(NextBookSearchTest, TheNextVolumeOfTheSeriesWhateverTheFilesAreCalled) {
  volume("c.epub", "Saga", "1");
  volume("a.epub", "Saga", "3");
  volume("b.epub", "saga", "2");
  volume("d.epub", "Another", "2");
  EXPECT_EQ(run(search("c.epub", "Saga", "1")), "b.epub");
  EXPECT_EQ(run(search("b.epub", "saga", "2")), "a.epub");
}

TEST_F(NextBookSearchTest, AVolumeBetweenTwoNumbersComesFirst) {
  volume("1.epub", "Saga", "2");
  volume("2.epub", "Saga", "3");
  volume("3.epub", "Saga", "2.5");
  EXPECT_EQ(run(search("1.epub", "Saga", "2")), "3.epub");
}

TEST_F(NextBookSearchTest, WithoutASeriesTheNextFileByNameAndNumber) {
  for (const char* name : {"Part 1.epub", "Part 10.txt", "Part 2.epub", "part 3.xtc", ".Part 1b.epub", "Part 1.jpg"}) {
    file(name);
  }
  fs::create_directories(fs::path(root_) / "Part 1a.epub");  // a folder
  EXPECT_EQ(run(search("Part 1.epub")), "Part 2.epub");
  EXPECT_EQ(run(search("Part 2.epub")), "part 3.xtc");
  EXPECT_EQ(run(search("part 3.xtc")), "Part 10.txt");
  EXPECT_EQ(run(search("Part 10.txt")), "");
  EXPECT_EQ(library_.parses, 0) << "names alone decide";
}

TEST_F(NextBookSearchTest, AfterTheLastVolumeTheNextFileByName) {
  volume("1.epub", "Saga", "1");
  volume("2.epub", "Saga", "2");
  volume("3.epub", "Another", "7");
  EXPECT_EQ(run(search("2.epub", "Saga", "2")), "3.epub");
}

TEST_F(NextBookSearchTest, ABookThatCannotBeReadIsPassedOver) {
  volume("1.epub", "Saga", "1");
  volume("2.epub", "Saga", "2");
  volume("3.epub", "Saga", "3");
  library_.unreadable.insert("2.epub");
  EXPECT_EQ(run(search("1.epub", "Saga", "1")), "3.epub");
}

// Opening a book takes about 0.3 s on a reader: one a step, and none for a book the Library has read already.
TEST_F(NextBookSearchTest, AStepOpensAtMostOneBookAndNoneTheLibraryKnows) {
  constexpr int kBooks = 40;
  for (int i = 1; i <= kBooks; ++i) {
    volume("v" + std::to_string(i) + ".epub", "Saga", std::to_string(i));
    if (i > kBooks / 2) library_.recorded.insert("v" + std::to_string(i) + ".epub");
  }
  EXPECT_EQ(run(search("v7.epub", "Saga", "7")), "v8.epub");
  EXPECT_GE(steps_, kBooks - 1);
  EXPECT_EQ(library_.parses, kBooks / 2 - 1);  // not the finished book itself
}

TEST_F(NextBookSearchTest, ALongFolderOfOtherFilesTakesSeveralSteps) {
  file("a.epub");
  file("z.epub");
  for (int i = 0; i < 300; ++i) file("picture " + std::to_string(i) + ".jpg");
  EXPECT_EQ(run(search("a.epub")), "z.epub");
  EXPECT_GT(steps_, 5);
}

TEST_F(NextBookSearchTest, AFolderThatIsGoneHasNoNextBook) {
  fs::remove_all(root_);
  EXPECT_EQ(run(search("a.epub", "Saga", "1")), "");
}

TEST_F(NextBookSearchTest, NothingIsFoundBeforeTheEnd) {
  volume("1.epub", "Saga", "1");
  volume("2.epub", "Saga", "2");
  volume("3.epub", "Saga", "3");
  NextBookSearch s = search("1.epub", "Saga", "1");
  ASSERT_TRUE(s.step());
  EXPECT_EQ(s.found(), "") << "a later book may still come before it";
}

}  // namespace
