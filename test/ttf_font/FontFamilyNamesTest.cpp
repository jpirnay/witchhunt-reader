// The sorted names of the font families (FontFamilyNames): one page in memory, the rest in a file. Whatever the number
// and the order of the families, every lookup gives what a sorted list held whole would.
#include <HalStorage.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <filesystem>
#include <map>
#include <random>
#include <string>
#include <vector>

#include "FontFamilyNames.h"
#include "TtfFontTestUtil.h"

namespace {

namespace fs = std::filesystem;

struct Added {
  std::string name;
  uint8_t root;
  bool outline;
};

struct List {
  std::string path;
  FontFamilyNames names;

  List() : path(pathOfTest()), names(path.c_str()) { fs::remove(path); }
  ~List() {
    works();
    fs::remove(path);
  }
  static std::string pathOfTest() {
    return (fs::temp_directory_path() / ("font_names_" + std::to_string(static_cast<long>(getpid())) + "_" +
                                         testing::UnitTest::GetInstance()->current_test_info()->name()))
        .string();
  }
  static void works() {
    HalFile::failWritesFrom = -1;
    HalFile::failReadIn = -1;
    HalFile::failReadInTimes = 1;
    HalStorage::failReadOpensOf.clear();
  }
  bool onCard() const { return fs::exists(path); }
  bool fill(const std::vector<Added>& families, const bool withFile = true) {
    names.begin(withFile);
    for (const Added& family : families) {
      if (!names.add(family.name.c_str(), family.root, family.outline)) return false;
    }
    return names.finish();
  }
};

std::string numbered(const int i) {
  char name[16];
  snprintf(name, sizeof(name), "Font %04d", i);
  return name;
}

std::vector<Added> families(const int count) {
  std::vector<Added> all;
  for (int i = count - 1; i >= 0; --i) all.push_back({numbered(i), 0, i % 3 == 0});
  return all;
}

// The list as it should be: by name, each as it was added first.
std::vector<Added> sorted(const std::vector<Added>& added) {
  std::map<std::string, Added> byName;
  for (const Added& family : added) byName.emplace(family.name, family);
  std::vector<Added> list;
  for (const auto& [name, family] : byName) list.push_back(family);
  return list;
}

// Every lookup of every family, in the order `order` gives.
void expectList(FontFamilyNames& names, const std::vector<Added>& list, const std::vector<size_t>& order) {
  std::vector<uint16_t> outlineBefore;
  uint16_t outlines = 0;
  for (const Added& family : list) {
    outlineBefore.push_back(outlines);
    if (family.outline) ++outlines;
  }
  ASSERT_EQ(list.size(), names.count());
  ASSERT_EQ(outlines, names.outlineCount());
  for (const size_t i : order) {
    FontFamilyNames::Family family;
    ASSERT_TRUE(names.byIndex(static_cast<uint16_t>(i), family)) << i;
    ASSERT_EQ(list[i].name, family.name) << i;
    ASSERT_EQ(i, family.index);
    ASSERT_EQ(outlineBefore[i], family.outlineIndex) << i;
    ASSERT_EQ(list[i].root, family.root) << family.name;
    ASSERT_EQ(list[i].outline, family.outline) << family.name;
    if (list[i].outline) {
      ASSERT_TRUE(names.outlineByIndex(outlineBefore[i], family)) << i;
      ASSERT_EQ(list[i].name, family.name) << i;
    }
  }
  for (const size_t i : order) {
    FontFamilyNames::Family family;
    ASSERT_TRUE(names.find(list[i].name.c_str(), family)) << list[i].name;
    ASSERT_EQ(i, family.index);
    // Not there: one that would come right after it, in its page or between two.
    ASSERT_FALSE(names.find((list[i].name + "\x01").c_str(), family));
  }
  FontFamilyNames::Family family;
  EXPECT_FALSE(names.byIndex(static_cast<uint16_t>(list.size()), family));
  EXPECT_FALSE(names.outlineByIndex(outlines, family));
  EXPECT_FALSE(names.find("", family)) << "before the first";
  EXPECT_FALSE(names.find("\xF0", family)) << "after the last";
  EXPECT_FALSE(names.leavesOut());
  EXPECT_FALSE(names.unread());
}

std::vector<size_t> inOrder(const size_t count) {
  std::vector<size_t> order(count);
  for (size_t i = 0; i < count; ++i) order[i] = i;
  return order;
}

}  // namespace

TEST(FontFamilyNames, AListOfOnePageIsNotWritten) {
  List list;
  EXPECT_TRUE(list.fill({}));
  expectList(list.names, {}, {});
  ASSERT_TRUE(list.fill(families(40)));
  EXPECT_FALSE(list.onCard());
  expectList(list.names, sorted(families(40)), inOrder(40));
}

TEST(FontFamilyNames, ALongListIsReadFromTheCardWhateverIsAskedFor) {
  std::mt19937 random(2030);
  for (const int count : {47, 200, 1000}) {
    SCOPED_TRACE(count);
    List list;
    ASSERT_TRUE(list.fill(families(count)));
    EXPECT_TRUE(list.onCard());
    std::vector<size_t> order = inOrder(static_cast<size_t>(count));
    expectList(list.names, sorted(families(count)), order);
    std::reverse(order.begin(), order.end());
    expectList(list.names, sorted(families(count)), order);
    std::shuffle(order.begin(), order.end(), random);
    expectList(list.names, sorted(families(count)), order);
  }
}

// Names of every length up to the longest, in any order, some in two or three roots.
TEST(FontFamilyNames, ItIsTheSortedListOfAnyNames) {
  std::mt19937 random(128);
  const auto below = [&random](const uint32_t n) { return static_cast<uint32_t>(random() % n); };
  for (int round = 0; round < 60; ++round) {
    SCOPED_TRACE(round);
    std::vector<std::vector<Added>> roots(3);
    const uint32_t count = below(400);
    for (uint32_t i = 0; i < count; ++i) {
      const uint32_t longest = round % 3 == 0 ? FontFamilyNames::kMaxNameBytes : 24;
      std::string name(1 + below(longest), 'a');
      for (char& c : name) c = static_cast<char>('A' + below(round % 2 == 0 ? 3 : 58));
      const uint32_t first = below(3);
      for (uint32_t root = first; root < 3; ++root) {
        if (root == first || below(4) == 0) roots[root].push_back({name, static_cast<uint8_t>(root), below(2) == 0});
      }
    }
    std::vector<Added> added;
    for (const auto& root : roots) added.insert(added.end(), root.begin(), root.end());
    List list;
    ASSERT_TRUE(list.fill(added));
    const std::vector<Added> expected = sorted(added);
    expectList(list.names, expected, inOrder(expected.size()));
    if (HasFatalFailure()) return;
  }
}

TEST(FontFamilyNames, ALongListTakesNoMemoryOfItsOwn) {
  const std::vector<Added> all = families(1000);
  List list;
  const size_t before = heapBytesPeak = heapBytesHeld;
  ASSERT_TRUE(list.fill(all));
  FontFamilyNames::Family family;
  for (uint16_t i = 0; i < 1000; i += 37) ASSERT_TRUE(list.names.byIndex(i, family));
  // The host's HalFile keeps the path it was opened with.
  EXPECT_LT(heapBytesPeak - before, 1024u);
}

// A list is drawn row by row: the pages it is in are read once each.
TEST(FontFamilyNames, AScreenOfRowsReadsAPageOrTwo) {
  List list;
  ASSERT_TRUE(list.fill(families(400)));
  FontFamilyNames::Family family;
  ASSERT_TRUE(list.names.byIndex(0, family));
  for (uint16_t first = 0; first + 15 <= 400; first += 15) {
    const size_t opens = HalFile::opens;
    for (uint16_t i = first; i < first + 15; ++i) ASSERT_TRUE(list.names.byIndex(i, family));
    EXPECT_LE(HalFile::opens - opens, 1u) << first;
  }
  const size_t opens = HalFile::opens;
  ASSERT_TRUE(list.names.byIndex(5, family));
  EXPECT_LE(HalFile::opens - opens, 5u) << "back to the start of 10 pages";
}

TEST(FontFamilyNames, TheFileGoesWithTheNamesThatNeededIt) {
  List list;
  ASSERT_TRUE(list.fill(families(100)));
  EXPECT_TRUE(list.onCard());
  ASSERT_TRUE(list.fill(families(20)));
  EXPECT_FALSE(list.onCard());
  expectList(list.names, sorted(families(20)), inOrder(20));
  ASSERT_TRUE(list.fill(families(300)));
  expectList(list.names, sorted(families(300)), inOrder(300));
}

// A full card, at any point of the file. The registry then reads the families again, for a list that says it is cut.
TEST(FontFamilyNames, WithoutTheFileItHasTheFirstNames) {
  const std::vector<Added> all = families(200);
  // Five runs, and then the five pages of the list.
  for (long from = 0; from < 10 * 512; from += 256) {
    SCOPED_TRACE(from);
    List list;
    HalFile::failWritesFrom = from;
    ASSERT_FALSE(list.fill(all));
    ASSERT_TRUE(list.fill(all, /*withFile=*/false));
    EXPECT_FALSE(list.onCard()) << "what was written of it is gone";
    EXPECT_TRUE(list.names.leavesOut());
    ASSERT_GT(list.names.count(), 40);
    ASSERT_LT(list.names.count(), 200);
    FontFamilyNames::Family family;
    for (uint16_t i = 0; i < list.names.count(); ++i) {
      ASSERT_TRUE(list.names.byIndex(i, family));
      EXPECT_EQ(numbered(i), family.name);
    }
    EXPECT_FALSE(list.names.unread());
  }
}

TEST(FontFamilyNames, AShortListWithoutTheFileIsWhole) {
  List list;
  ASSERT_TRUE(list.fill(families(30), /*withFile=*/false));
  expectList(list.names, sorted(families(30)), inOrder(30));
}

// The long name goes in first and makes way for the names before it; a later short one, which would fit in the room it
// left, must not stand in the list in its place.
TEST(FontFamilyNames, ANameThatMadeWayLetsNoLaterOneIn) {
  std::vector<Added> all;
  for (int i = 0; i < 38; ++i) all.push_back({numbered(i), 0, false});
  const std::string longName = "Font 9" + std::string(100, 'x');
  all.insert(all.begin(), {longName, 0, true});
  all.push_back({"Z", 0, true});
  List cut;
  ASSERT_TRUE(cut.fill(all, /*withFile=*/false));
  EXPECT_TRUE(cut.names.leavesOut());
  EXPECT_EQ(0, cut.names.outlineCount());
  FontFamilyNames::Family family;
  ASSERT_GT(cut.names.count(), 30);
  for (uint16_t i = 0; i < cut.names.count(); ++i) {
    ASSERT_TRUE(cut.names.byIndex(i, family));
    EXPECT_EQ(numbered(i), family.name);
  }
  List whole;
  ASSERT_TRUE(whole.fill(all));
  expectList(whole.names, sorted(all), inOrder(40));
}

TEST(FontFamilyNames, AReadThatFailsOnceGoesThroughAndOneThatDoesNotIsSaid) {
  List list;
  ASSERT_TRUE(list.fill(families(200)));
  FontFamilyNames::Family family;
  ASSERT_TRUE(list.names.byIndex(0, family));
  HalFile::failReadIn = 1;
  ASSERT_TRUE(list.names.byIndex(199, family));
  EXPECT_EQ(numbered(199), family.name);
  EXPECT_FALSE(list.names.unread());

  HalStorage::failReadOpensOf = list.path;
  EXPECT_FALSE(list.names.byIndex(0, family));
  EXPECT_FALSE(list.names.find("Font 0000", family));
  EXPECT_TRUE(list.names.unread());
  List::works();
  ASSERT_TRUE(list.names.byIndex(0, family)) << "the card reads again";
  EXPECT_EQ(numbered(0), family.name);
  EXPECT_TRUE(list.names.unread()) << "until the names are read anew";
}

// Something else than the list in the file: another card, or a file changed over the network.
TEST(FontFamilyNames, AFileThatIsNotTheListGivesNothing) {
  List list;
  ASSERT_TRUE(list.fill(families(200)));
  const auto size = fs::file_size(list.path);
  FontFamilyNames::Family family;
  for (const char filling : {'\0', '\1', 'A', '\xFF'}) {
    ASSERT_TRUE(list.fill(families(200)));
    HalFile file;
    ASSERT_TRUE(Storage.openFileForWrite("TEST", list.path, file));
    const std::string bytes(size, filling);
    file.write(bytes.data(), bytes.size());
    file.close();
    for (uint16_t i = 0; i < 100; ++i) EXPECT_FALSE(list.names.byIndex(i, family));
    EXPECT_FALSE(list.names.find("Font 0003", family));
    EXPECT_TRUE(list.names.unread());
  }
}
