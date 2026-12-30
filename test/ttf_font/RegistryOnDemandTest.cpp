// The names of the SD fonts are read from the card when first asked for, not at boot, and a family with its files when
// it is wanted, one folder each (SdCardFontRegistry::findOnCard): a list of them all cost the X3 ~12 KB of heap and
// 0.75 s of its boot for 23 families (2026-11-15). What is read alone must be what is named, or a book would draw what
// no menu offers.
#include <HalStorage.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "SdCardFontRegistry.h"
#include "TtfBuilder.h"
#include "TtfFontTestUtil.h"
#include "TtfTestUtil.h"
#include "esp_heap_caps.h"

namespace {

namespace fs = std::filesystem;

// Three fonts roots of their own, the primary first, as the card's three are read.
struct Card {
  fs::path dir;
  std::string rootPaths[3];
  const char* roots[3] = {};
  std::string namesFile;
  Card() {
    dir = fs::temp_directory_path() / ("registry_on_demand_" + std::to_string(static_cast<long>(getpid())) + "_" +
                                       testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(dir);
    for (int r = 0; r < 3; ++r) {
      rootPaths[r] = (dir / ("root" + std::to_string(r))).string();
      fs::create_directories(rootPaths[r]);
      roots[r] = rootPaths[r].c_str();
    }
    namesFile = (dir / "font_names.bin").string();
  }
  ~Card() { fs::remove_all(dir); }
  // A path that no file can be made at.
  std::string refusedFile() const {
    std::ofstream(dir / "a_file") << "in the way";
    return (dir / "a_file" / "font_names.bin").string();
  }
  void add(const int root, const std::string& family, const std::string& file,
           const std::vector<uint8_t>& bytes = {1, 2, 3}) const {
    const fs::path folder = fs::path(rootPaths[root]) / family;
    fs::create_directories(folder);
    if (file.empty()) return;
    std::ofstream out(folder / file, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  }
};

std::vector<uint8_t> outlineFont() {
  ttf_test::Font font;
  font.os2 = true;
  font.os2Selection = 0x40;  // REGULAR
  font.glyphs.resize(1);
  font.glyphs[0].contours = {ttf_test::rect(0, 0, 64, 64)};
  return ttf_test::buildFont(font);
}

// A card with what is named and what is left out.
void fill(const Card& card) {
  card.add(0, "Bitter", "Bitter_12.cpfont");
  card.add(0, "Bitter", "Bitter_14.cpfont", {1, 2, 3, 4, 5});
  card.add(0, "Literata", "Literata-Regular.ttf", outlineFont());
  card.add(0, "Literata", "Literata-Bold.ttf", outlineFont());
  card.add(0, "Shared", "Shared_10.cpfont");  // the primary wins over root 1's
  card.add(1, "Shared", "Shared_12.cpfont");
  card.add(0, "OnlyLater", "");  // empty in the primary: root 1's is the family
  card.add(1, "OnlyLater", "OnlyLater_10.cpfont");
  card.add(2, "Visible", "Visible_16.cpfont");
  card.add(0, "Empty", "");
  card.add(0, "NoFonts", "readme.txt");
  card.add(0, "Foo__staging", "Foo_10.cpfont");
  card.add(1, "Foo__backup", "Foo_10.cpfont");  // in the primary it would be put back
  card.add(0, ".Hidden", "Hidden_10.cpfont");
  card.add(0, "_Mac", "Mac_10.cpfont");
  card.add(0, "ChineseUI", "ChineseUI_14.cpfont");  // a CJK UI pack: no reading font
}

void expectSameRecord(const SdCardFontFamilyInfo& walked, const SdCardFontFamilyInfo& alone) {
  EXPECT_EQ(walked.name, alone.name);
  ASSERT_EQ(walked.files.size(), alone.files.size()) << walked.name;
  for (size_t f = 0; f < walked.files.size(); ++f) {
    EXPECT_EQ(walked.files[f].path, alone.files[f].path);
    EXPECT_EQ(walked.files[f].pointSize, alone.files[f].pointSize);
    EXPECT_EQ(walked.files[f].style, alone.files[f].style);
    EXPECT_EQ(walked.files[f].fileBytes, alone.files[f].fileBytes);
  }
  EXPECT_EQ(walked.filesKey(), alone.filesKey());
}

std::vector<std::string> namesOf(const SdCardFontRegistry& registry) {
  std::vector<std::string> names;
  for (uint16_t i = 0; i < registry.nameCount(); ++i) names.push_back(registry.name(i));
  return names;
}

// The families forEachFamily() visits, sorted by name.
std::vector<SdCardFontFamilyInfo> walk(const SdCardFontRegistry& registry,
                                       const SdCardFontRegistry::Kind kind = SdCardFontRegistry::Kind::All) {
  std::vector<SdCardFontFamilyInfo> families;
  registry.forEachFamily(
      [](void* ctx, const SdCardFontFamilyInfo& family) {
        static_cast<std::vector<SdCardFontFamilyInfo>*>(ctx)->push_back(family);
      },
      &families, kind);
  std::sort(families.begin(), families.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
  return families;
}

SdCardFontFamilyInfo readAlone(const SdCardFontRegistry& registry, const char* const name) {
  SdCardFontFamilyInfo family;
  EXPECT_EQ(HalStorage::Found::Yes, registry.findOnCard(name, family)) << name;
  return family;
}

std::string rootOf(const SdCardFontFamilyInfo& family) {
  return family.files.empty() ? "" : fs::path(family.files.front().path).parent_path().parent_path().string();
}

}  // namespace

TEST(RegistryOnDemand, AFamilyIsTheFirstRootsThatHoldsOne) {
  const Card card;
  fill(card);
  const SdCardFontRegistry registry(card.roots, 3, card.namesFile.c_str());
  EXPECT_EQ((std::vector<std::string>{"Bitter", "Literata", "OnlyLater", "Shared", "Visible"}), namesOf(registry));
  EXPECT_EQ(rootOf(readAlone(registry, "Shared")), card.rootPaths[0]);
  EXPECT_EQ(rootOf(readAlone(registry, "OnlyLater")), card.rootPaths[1]);
}

TEST(RegistryOnDemand, AFolderThatIsNotNamedIsNotReadAlone) {
  const Card card;
  fill(card);
  const SdCardFontRegistry registry(card.roots, 3, card.namesFile.c_str());
  const char* const leftOut[] = {"Empty", "NoFonts",   "Foo__staging", "Foo__backup", ".Hidden",
                                 "_Mac",  "ChineseUI", "bitter",       "Missing",     ""};
  for (const char* name : leftOut) {
    SdCardFontFamilyInfo family;
    family.name = "stale";
    family.files.push_back({"/stale", 14, 0, 1});
    EXPECT_EQ(HalStorage::Found::No, registry.findOnCard(name, family)) << name;
    EXPECT_TRUE(family.name.empty()) << name;
    EXPECT_TRUE(family.files.empty()) << name;
  }
  for (const char* name : leftOut) EXPECT_EQ(-1, registry.nameIndex(name)) << name;
}

// An install moves the family there aside before the new one takes its place. After a power cut between the two that is
// the only copy.
TEST(RegistryOnDemand, AFamilyThatACutInstallSetAsideIsFoundAgain) {
  for (const bool alone : {false, true}) {
    SCOPED_TRACE(alone ? "read alone" : "with the names");
    const Card card;
    fill(card);
    card.add(0, "Cut__backup", "Cut_10.cpfont");
    const SdCardFontRegistry registry(card.roots, 3, card.namesFile.c_str());
    if (alone) {
      EXPECT_EQ(1u, readAlone(registry, "Cut").files.size());
    } else {
      EXPECT_NE(-1, registry.nameIndex("Cut"));
    }
    EXPECT_TRUE(fs::exists(fs::path(card.rootPaths[0]) / "Cut" / "Cut_10.cpfont"));
    EXPECT_FALSE(fs::exists(fs::path(card.rootPaths[0]) / "Cut__backup"));
  }
}

TEST(RegistryOnDemand, WhatAnInstallLeftBesideTheNewFamilyGoes) {
  const Card card;
  card.add(0, "Done", "Done_12.cpfont");
  card.add(0, "Done__backup", "Done_10.cpfont");
  card.add(1, "Theirs__backup", "Theirs_10.cpfont");  // the other roots are only read
  const SdCardFontRegistry registry(card.roots, 3, card.namesFile.c_str());
  ASSERT_EQ(1, registry.nameCount());
  EXPECT_EQ(12, readAlone(registry, "Done").files.front().pointSize);
  EXPECT_FALSE(fs::exists(fs::path(card.rootPaths[0]) / "Done__backup"));
  EXPECT_TRUE(fs::exists(fs::path(card.rootPaths[1]) / "Theirs__backup"));
}

TEST(RegistryOnDemand, TheNamesAreReadWhenFirstAskedForAndAgainAfterAnInstall) {
  const Card card;
  fill(card);
  const size_t atStart = HalFile::folderOpens;
  SdCardFontRegistry registry(card.roots, 3, card.namesFile.c_str());
  EXPECT_EQ(atStart, HalFile::folderOpens) << "nothing at boot";
  EXPECT_EQ(5, registry.nameCount());
  EXPECT_GT(HalFile::folderOpens, atStart);
  EXPECT_EQ(0u, registry.generation()) << "a read on first use says nothing of a change on the card";

  const size_t named = HalFile::folderOpens;
  registry.forgetCutNames();  // the next screen: none was cut
  card.add(0, "Added", "Added_12.cpfont");
  EXPECT_EQ(5, registry.nameCount());
  EXPECT_EQ("Literata", registry.name(1));
  EXPECT_EQ(3, registry.nameIndex("Shared"));
  EXPECT_EQ("", registry.name(5));
  EXPECT_EQ(-1, registry.nameIndex("Empty"));
  EXPECT_EQ(-1, registry.nameIndex(nullptr));
  EXPECT_EQ(named, HalFile::folderOpens) << "a menu that counts and labels the options reads nothing";

  EXPECT_TRUE(registry.discover());
  EXPECT_EQ(1u, registry.generation()) << "discover(), as an install asks for it, does";
  EXPECT_EQ(6, registry.nameCount());
  EXPECT_EQ("Added", registry.name(0));
}

TEST(RegistryOnDemand, TheFolderNamesComeWithNoFontRead) {
  const Card card;
  fill(card);
  const SdCardFontRegistry registry(card.roots, 3, card.namesFile.c_str());
  std::vector<std::string> names;
  registry.forEachFamilyFolder(
      [](void* ctx, const char* name) {
        static_cast<std::vector<std::string>*>(ctx)->push_back(name);
        return true;
      },
      &names);
  std::sort(names.begin(), names.end());
  // Folders with no font the reader draws come too; the hidden, staging, backup and CJK UI ones do not.
  EXPECT_EQ((std::vector<std::string>{"Bitter", "Empty", "Literata", "NoFonts", "OnlyLater", "OnlyLater", "Shared",
                                      "Shared", "Visible"}),
            names);

  int visited = 0;
  registry.forEachFamilyFolder(
      [](void* ctx, const char*) {
        ++*static_cast<int*>(ctx);
        return false;
      },
      &visited);
  EXPECT_EQ(1, visited) << "a visit that returns false ends the walk";
}

// The Backup Font setting offers these alone: a .cpfont family has the font area to itself, so it cannot be one.
TEST(RegistryOnDemand, TheOutlineFamiliesAreListedByNameToo) {
  const Card card;
  fill(card);
  card.add(1, "Zilla", "Zilla-Regular.ttf", outlineFont());
  SdCardFontRegistry registry(card.roots, 3, card.namesFile.c_str());
  EXPECT_EQ(2, registry.outlineCount());
  EXPECT_EQ("Literata", registry.outlineName(0));
  EXPECT_EQ("Zilla", registry.outlineName(1));
  EXPECT_EQ("", registry.outlineName(2));
  EXPECT_EQ(0, registry.outlineIndex("Literata"));
  EXPECT_EQ(1, registry.outlineIndex("Zilla"));
  EXPECT_EQ(-1, registry.outlineIndex("Bitter")) << "a .cpfont family";
  EXPECT_EQ(-1, registry.outlineIndex("Missing"));
  EXPECT_EQ(-1, registry.outlineIndex(nullptr));
  EXPECT_EQ("Zilla", registry.name(5)) << "among all the names it is spelled the same";
  EXPECT_EQ(5, registry.nameIndex("Zilla"));
  for (uint16_t i = 0; i < registry.nameCount(); ++i) {
    EXPECT_EQ(registry.outlineIndex(registry.name(i).c_str()) >= 0, registry.outline(i)) << registry.name(i);
  }
  EXPECT_FALSE(registry.outline(registry.nameCount())) << "past the end";

  const Card none;
  const SdCardFontRegistry empty(none.roots, 3);
  EXPECT_EQ(0, empty.outlineCount());
  EXPECT_EQ("", empty.outlineName(0));
}

namespace {

std::string numbered(const int i) {
  char name[16];
  snprintf(name, sizeof(name), "Font %03d", i);
  return name;
}

// `count` families of four sizes, "Font 000" on, made last name first: the order on the card is not the list's.
void fillWithFamilies(const Card& card, const int count) {
  for (int i = count - 1; i >= 0; --i) {
    for (const char* size : {"_12", "_14", "_16", "_18"}) card.add(0, numbered(i), numbered(i) + size + ".cpfont");
  }
}

// The most the test's heap held during `read`, over what it held before.
template <typename Read>
size_t peakOf(const Read& read) {
  const size_t before = heapBytesPeak = heapBytesHeld;
  read();
  return heapBytesPeak - before;
}

// What the host's HalFile takes for a walk of `path`: it lists a folder whole, where the card gives entry by entry.
size_t walkPeak(const std::string& path) {
  return peakOf([&path] {
    HalFile dir = Storage.open(path.c_str());
    for (HalFile entry = dir.openNextFile(); entry; entry = dir.openNextFile()) {
    }
  });
}

}  // namespace

// Settings and the reader menu read the names. 110 families were as many as an X3 had the memory to read whole, and 128
// as many as the menus then offered.
TEST(RegistryManyFamilies, AllAreNamedAndOneFamilyIsReadAtATime) {
  size_t peak[2];
  for (const int count : {60, 700}) {
    const Card card;
    fillWithFamilies(card, count);
    const SdCardFontRegistry registry(card.roots, 3, card.namesFile.c_str());
    const size_t walk = walkPeak(card.roots[0]);
    peak[count == 700] = peakOf([&registry] { registry.nameCount(); }) - walk;
    ASSERT_EQ(count, registry.nameCount());
    for (int i = 0; i < count; ++i) {
      ASSERT_EQ(numbered(i), registry.name(static_cast<uint16_t>(i)));
      ASSERT_EQ(i, registry.nameIndex(numbered(i).c_str()));
    }
    EXPECT_FALSE(registry.leavesOut());
    EXPECT_FALSE(registry.mayLackNames());
  }
  EXPECT_LT(peak[1], peak[0] + 256) << "whatever the card holds: " << peak[0];
}

TEST(RegistryManyFamilies, AnInstallAmongManyIsNamedInItsPlace) {
  const Card card;
  fillWithFamilies(card, 150);
  SdCardFontRegistry registry(card.roots, 3, card.namesFile.c_str());
  ASSERT_EQ(150, registry.nameCount());
  card.add(0, numbered(70) + "a", "New_12.cpfont");
  registry.discover();
  ASSERT_EQ(151, registry.nameCount());
  EXPECT_EQ(numbered(70), registry.name(70));
  EXPECT_EQ(numbered(70) + "a", registry.name(71));
  EXPECT_EQ(numbered(71), registry.name(72));
}

// The card takes no file for the names (it is full): the list ends with the first page of them, and says so.
TEST(RegistryManyFamilies, NamesThatTheCardDoesNotTakeAreTheLastOnes) {
  const Card card;
  fillWithFamilies(card, 200);
  card.add(1, "Zilla", "Zilla_12.cpfont");
  const std::string refused = card.refusedFile();
  SdCardFontRegistry registry(card.roots, 3, refused.c_str());
  const uint16_t count = registry.nameCount();
  EXPECT_GT(count, 40);
  EXPECT_LT(count, 200);
  for (uint16_t i = 0; i < count; ++i) EXPECT_EQ(numbered(i), registry.name(i));
  EXPECT_TRUE(registry.leavesOut());
  EXPECT_TRUE(registry.mayLackNames());
  EXPECT_EQ(-1, registry.nameIndex("Zilla"));
  SdCardFontFamilyInfo family;
  EXPECT_EQ(HalStorage::Found::Yes, registry.findOnCard("Zilla", family)) << "a font chosen before is still drawn";
}

TEST(RegistryManyFamilies, AFolderWithoutAFontIsNoFamilyLeftOut) {
  const Card card;
  fillWithFamilies(card, 30);
  card.add(0, "Zero", "readme.txt");
  const std::string refused = card.refusedFile();
  const SdCardFontRegistry registry(card.roots, 3, refused.c_str());
  EXPECT_EQ(30, registry.nameCount());
  EXPECT_FALSE(registry.leavesOut());
}

// The page of names that is asked for does not come: the next screen reads them all anew.
TEST(RegistryManyFamilies, NamesThatTheCardDoesNotGiveAreReadAgainAtTheNextScreen) {
  const Card card;
  fillWithFamilies(card, 200);
  SdCardFontRegistry registry(card.roots, 3, card.namesFile.c_str());
  ASSERT_EQ(200, registry.nameCount());
  EXPECT_EQ(numbered(0), registry.name(0));
  fs::remove(card.namesFile);
  EXPECT_EQ("", registry.name(199));
  EXPECT_EQ(-1, registry.nameIndex(numbered(199).c_str()));
  EXPECT_TRUE(registry.mayLackNames());
  registry.forgetCutNames();
  EXPECT_EQ(numbered(199), registry.name(199));
  EXPECT_FALSE(registry.mayLackNames());
}

TEST(RegistryManyFamilies, AFamilyOfTwoRootsIsNamedOnce) {
  const Card card;
  fillWithFamilies(card, 130);
  for (const int i : {5, 60, 129}) card.add(1, numbered(i), numbered(i) + "_10.cpfont");
  const SdCardFontRegistry registry(card.roots, 3, card.namesFile.c_str());
  ASSERT_EQ(130, registry.nameCount());
  EXPECT_EQ(numbered(6), registry.name(6));
  const auto families = walk(registry);
  ASSERT_EQ(130u, families.size());
  for (const auto& family : families) EXPECT_EQ(4u, family.files.size()) << "the primary root's: " << family.name;
}

// The web's font list is written from this, one family at a time, and the font picker finds with it the previews to
// make.
TEST(RegistryManyFamilies, EachNamedFamilyIsVisitedOnceWithItsFiles) {
  const Card card;
  fill(card);
  const SdCardFontRegistry registry(card.roots, 3, card.namesFile.c_str());
  const auto families = walk(registry);
  ASSERT_EQ(registry.nameCount(), families.size());
  for (uint16_t i = 0; i < registry.nameCount(); ++i) {
    EXPECT_EQ(registry.name(i), families[i].name);
    expectSameRecord(families[i], readAlone(registry, registry.name(i).c_str()));
  }
}

// An outline file is opened for its style, the slow part of the walk: 42 ms a family on the X3.
TEST(RegistryManyFamilies, AWalkOfTheCpfontFamiliesReadsNoOutlineFile) {
  const Card card;
  fill(card);
  const SdCardFontRegistry registry(card.roots, 3, card.namesFile.c_str());
  ASSERT_EQ(5, registry.nameCount());
  const size_t before = HalFile::bytesRead;
  const auto families = walk(registry, SdCardFontRegistry::Kind::Cpfont);
  EXPECT_EQ(before, HalFile::bytesRead);
  walk(registry);
  EXPECT_LT(before, HalFile::bytesRead) << "with every family it does";
  ASSERT_EQ(4u, families.size());
  for (const auto& family : families) EXPECT_FALSE(family.ttf()) << family.name;
}

// What the font picker does with a card full of fonts. The list it had held ~0.5 KB of each family.
TEST(RegistryManyFamilies, AWalkHoldsOneFamilyWhateverTheCardHolds) {
  size_t peak[2];
  for (const int count : {10, 120}) {
    const Card card;
    fillWithFamilies(card, count);
    const SdCardFontRegistry registry(card.roots, 3, card.namesFile.c_str());
    ASSERT_EQ(count, registry.nameCount());
    const size_t folders = walkPeak(card.roots[0]);
    int visited = 0;
    peak[count == 120] =
        peakOf([&] {
          registry.forEachFamily([](void* ctx, const SdCardFontFamilyInfo&) { ++*static_cast<int*>(ctx); }, &visited);
        }) -
        folders;
    EXPECT_EQ(count, visited);
  }
  EXPECT_LT(peak[1], peak[0] + 256) << peak[0];
}

// The names read in a book with an outline font hold every family. One that has become too large for the font area is
// not found by its name, and the ones beside it are.
TEST(RegistryOnDemand, AFamilyThatNoLongerFitsIsNotFound) {
  const Card card;
  fill(card);
  SdCardFontRegistry registry(card.roots, 3, card.namesFile.c_str());
  registry.setTtfFits([](const uint32_t*, const uint32_t*, uint8_t) { return true; });
  ASSERT_EQ(5, registry.nameCount());
  registry.setTtfFits([](const uint32_t*, const uint32_t*, uint8_t) { return false; });
  for (const std::string& name : namesOf(registry)) {
    SdCardFontFamilyInfo family;
    EXPECT_EQ(name == "Literata" ? HalStorage::Found::No : HalStorage::Found::Yes,
              registry.findOnCard(name.c_str(), family))
        << name;
  }
}

// A copy of a whole collection in one folder: one family, made of the few files that serve its styles.
TEST(RegistryManyFamilies, AFolderOfHundredsOfFontFilesHoldsOnlyTheCandidates) {
  size_t peak[2];
  std::string chosen[2];
  for (const int count : {20, 300}) {
    const Card card;
    const std::vector<uint8_t> font = outlineFont();
    for (int i = 0; i < count; ++i) card.add(0, "All", numbered(i) + ".ttf", font);
    const SdCardFontRegistry registry(card.roots, 3, card.namesFile.c_str());
    SdCardFontFamilyInfo family;
    const size_t walk = walkPeak(std::string(card.roots[0]) + "/All");
    peak[count == 300] = peakOf([&] { registry.findOnCard("All", family); }) - walk;
    ASSERT_EQ(1u, family.files.size());
    chosen[count == 300] = fs::path(family.files[0].path).filename().string();
  }
  EXPECT_EQ(numbered(0) + ".ttf", chosen[0]);
  EXPECT_EQ(chosen[0], chosen[1]);
  EXPECT_LT(peak[1], peak[0] + 1024) << peak[0];
}

// The candidates kept while a folder is read must give the choice that all its files would, in whatever order they
// come.
TEST(RegistryManyFamilies, TheCandidatesGiveTheChoiceOfAllFiles) {
  uint32_t seed = 182;
  const auto random = [&seed](const uint32_t below) {
    seed = seed * 1103515245u + 12345u;
    return (seed >> 16) % below;
  };
  for (int round = 0; round < 5000; ++round) {
    const size_t count = 1 + random(30);
    std::vector<ttf::FileProbe> probes(count);
    for (auto& probe : probes) {
      probe.style = static_cast<int>(random(5)) - 1;
      probe.weight = static_cast<uint16_t>(100 * (1 + random(9)));
      probe.variable = random(4) == 0;
    }
    int all[4];
    const bool any = ttf::assignStyles(probes.data(), count, all);

    std::vector<size_t> order(count);
    for (size_t i = 0; i < count; ++i) order[i] = i;
    for (size_t i = count; i > 1; --i) std::swap(order[i - 1], order[random(static_cast<uint32_t>(i))]);
    ttf::StyleCandidates candidates;
    for (const size_t i : order)
      candidates.offer(numbered(static_cast<int>(i)).c_str(), static_cast<uint32_t>(i), probes[i]);
    const ttf::StyleCandidates::File* chosen[4];
    ASSERT_EQ(any, candidates.assign(chosen)) << "round " << round;
    if (!any) continue;
    for (int style = 0; style < 4; ++style) {
      ASSERT_EQ(all[style] < 0, chosen[style] == nullptr) << "round " << round << " style " << style;
      if (chosen[style]) {
        ASSERT_EQ(static_cast<uint32_t>(all[style]), chosen[style]->bytes) << "round " << round << " style " << style;
      }
    }
  }
}
