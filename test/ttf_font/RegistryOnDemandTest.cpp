// The SD font list is read from the card when first asked for, not at boot, and a book reads only the families it
// draws, one folder each (SdCardFontRegistry::findOnCard): the list cost the X3 ~12 KB of heap and 0.75 s of its boot
// for 23 families (2026-11-15). A family read alone must be the record the list holds, or a book would draw what no
// list offers.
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
  Card() {
    dir = fs::temp_directory_path() / ("registry_on_demand_" + std::to_string(static_cast<long>(getpid())) + "_" +
                                       testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(dir);
    for (int r = 0; r < 3; ++r) {
      rootPaths[r] = (dir / ("root" + std::to_string(r))).string();
      fs::create_directories(rootPaths[r]);
      roots[r] = rootPaths[r].c_str();
    }
  }
  ~Card() { fs::remove_all(dir); }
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

// A card with what the list reads and what it leaves out.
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

void expectSameRecord(const SdCardFontFamilyInfo& listed, const SdCardFontFamilyInfo& alone) {
  EXPECT_EQ(listed.name, alone.name);
  ASSERT_EQ(listed.files.size(), alone.files.size()) << listed.name;
  for (size_t f = 0; f < listed.files.size(); ++f) {
    EXPECT_EQ(listed.files[f].path, alone.files[f].path);
    EXPECT_EQ(listed.files[f].pointSize, alone.files[f].pointSize);
    EXPECT_EQ(listed.files[f].style, alone.files[f].style);
    EXPECT_EQ(listed.files[f].fileBytes, alone.files[f].fileBytes);
  }
  EXPECT_EQ(listed.filesKey(), alone.filesKey());
}

}  // namespace

TEST(RegistryOnDemand, AFamilyReadAloneIsTheRecordTheListHolds) {
  const Card card;
  fill(card);
  const SdCardFontRegistry registry(card.roots, 3);
  std::vector<std::string> names;
  for (const auto& family : registry.getFamilies()) names.push_back(family.name);
  EXPECT_EQ((std::vector<std::string>{"Bitter", "Literata", "OnlyLater", "Shared", "Visible"}), names);

  for (const auto& listed : registry.getFamilies()) {
    SdCardFontFamilyInfo alone;
    ASSERT_EQ(HalStorage::Found::Yes, registry.findOnCard(listed.name.c_str(), alone)) << listed.name;
    expectSameRecord(listed, alone);
  }
  EXPECT_EQ(fs::path(registry.findFamily("Shared")->files.front().path).parent_path().parent_path().string(),
            card.rootPaths[0]);
  EXPECT_EQ(fs::path(registry.findFamily("OnlyLater")->files.front().path).parent_path().parent_path().string(),
            card.rootPaths[1]);
}

TEST(RegistryOnDemand, ANameTheListLeavesOutIsNotReadAlone) {
  const Card card;
  fill(card);
  const SdCardFontRegistry registry(card.roots, 3);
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
  EXPECT_FALSE(registry.listed()) << "findOnCard() is a read of one folder, not of the list";
  for (const char* name : leftOut) EXPECT_EQ(nullptr, registry.findFamily(name)) << name;
}

// An install moves the family there aside before the new one takes its place. After a power cut between the two that is
// the only copy.
TEST(RegistryOnDemand, AFamilyThatACutInstallSetAsideIsFoundAgain) {
  for (const bool alone : {false, true}) {
    SCOPED_TRACE(alone ? "read alone" : "with the list");
    const Card card;
    fill(card);
    card.add(0, "Cut__backup", "Cut_10.cpfont");
    const SdCardFontRegistry registry(card.roots, 3);
    SdCardFontFamilyInfo family;
    if (alone) {
      EXPECT_EQ(HalStorage::Found::Yes, registry.findOnCard("Cut", family));
    } else if (const auto* listed = registry.findFamily("Cut")) {
      family = *listed;
    }
    EXPECT_EQ("Cut", family.name);
    EXPECT_EQ(1u, family.files.size());
    EXPECT_TRUE(fs::exists(fs::path(card.rootPaths[0]) / "Cut" / "Cut_10.cpfont"));
    EXPECT_FALSE(fs::exists(fs::path(card.rootPaths[0]) / "Cut__backup"));
  }
}

TEST(RegistryOnDemand, WhatAnInstallLeftBesideTheNewFamilyGoes) {
  const Card card;
  card.add(0, "Done", "Done_12.cpfont");
  card.add(0, "Done__backup", "Done_10.cpfont");
  card.add(1, "Theirs__backup", "Theirs_10.cpfont");  // the other roots are only read
  const SdCardFontRegistry registry(card.roots, 3);
  ASSERT_EQ(1, registry.getFamilyCount());
  EXPECT_EQ(12, registry.getFamilies().front().files.front().pointSize);
  EXPECT_FALSE(fs::exists(fs::path(card.rootPaths[0]) / "Done__backup"));
  EXPECT_TRUE(fs::exists(fs::path(card.rootPaths[1]) / "Theirs__backup"));
}

TEST(RegistryOnDemand, TheListIsReadWhenFirstAskedForAndAgainAfterARelease) {
  const Card card;
  fill(card);
  SdCardFontRegistry registry(card.roots, 3);
  EXPECT_FALSE(registry.listed());
  EXPECT_EQ(0u, registry.generation());

  EXPECT_EQ(5, registry.getFamilyCount());
  EXPECT_TRUE(registry.listed());
  EXPECT_EQ(0u, registry.generation()) << "a read on first use says nothing of a change on the card";

  registry.release();
  EXPECT_FALSE(registry.listed());
  card.add(0, "Added", "Added_12.cpfont");
  EXPECT_EQ(0, registry.getFamilyIndex("Added")) << "the list read again holds what the card holds now";
  EXPECT_EQ(0u, registry.generation());

  EXPECT_TRUE(registry.discover());
  EXPECT_EQ(1u, registry.generation()) << "discover(), as an install asks for it, does";
}

TEST(RegistryOnDemand, TheFolderNamesComeWithNoFontRead) {
  const Card card;
  fill(card);
  const SdCardFontRegistry registry(card.roots, 3);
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
  EXPECT_FALSE(registry.listed());

  int visited = 0;
  registry.forEachFamilyFolder(
      [](void* ctx, const char*) {
        ++*static_cast<int*>(ctx);
        return false;
      },
      &visited);
  EXPECT_EQ(1, visited) << "a visit that returns false ends the walk";
}

TEST(RegistryOnDemand, TheNamesOutlastTheList) {
  const Card card;
  fill(card);
  SdCardFontRegistry registry(card.roots, 3);
  ASSERT_EQ(5, registry.nameCount());
  EXPECT_FALSE(registry.listed()) << "read for the names alone, the list is not kept";
  const char* const first = registry.name(0);
  EXPECT_EQ(5, registry.getFamilyCount());
  EXPECT_EQ(first, registry.name(0)) << "a read of the list on first use keeps the names handed out";
  for (uint8_t i = 0; i < registry.nameCount(); ++i) {
    EXPECT_EQ(registry.getFamilies()[i].name, registry.name(i));
    EXPECT_EQ(i, registry.nameIndex(registry.name(i)));
  }
  EXPECT_STREQ("", registry.name(5));
  EXPECT_EQ(-1, registry.nameIndex("Empty"));
  EXPECT_EQ(-1, registry.nameIndex(nullptr));

  registry.release();
  EXPECT_EQ(5, registry.nameCount());
  EXPECT_STREQ("Literata", registry.name(1));
  EXPECT_EQ(3, registry.nameIndex("Shared"));
  EXPECT_FALSE(registry.listed()) << "a menu that counts and labels the options reads nothing";

  card.add(0, "Added", "Added_12.cpfont");
  EXPECT_TRUE(registry.discover());
  EXPECT_EQ(6, registry.nameCount()) << "a read of the list names what it read";
  EXPECT_STREQ("Added", registry.name(0));
}

// The Backup Font setting offers these alone: a .cpfont family has the font area to itself, so it cannot be one.
TEST(RegistryOnDemand, TheOutlineFamiliesAreListedByNameToo) {
  const Card card;
  fill(card);
  card.add(1, "Zilla", "Zilla-Regular.ttf", outlineFont());
  SdCardFontRegistry registry(card.roots, 3);
  EXPECT_EQ(2, registry.outlineCount());
  EXPECT_FALSE(registry.listed()) << "read for the names alone, the list is not kept";
  EXPECT_STREQ("Literata", registry.outlineName(0));
  EXPECT_STREQ("Zilla", registry.outlineName(1));
  EXPECT_STREQ("", registry.outlineName(2));
  EXPECT_EQ(0, registry.outlineIndex("Literata"));
  EXPECT_EQ(1, registry.outlineIndex("Zilla"));
  EXPECT_EQ(-1, registry.outlineIndex("Bitter")) << "a .cpfont family";
  EXPECT_EQ(-1, registry.outlineIndex("Missing"));
  EXPECT_EQ(-1, registry.outlineIndex(nullptr));
  EXPECT_STREQ("Zilla", registry.name(5)) << "among all the names it is spelled the same";
  EXPECT_EQ(5, registry.nameIndex("Zilla"));

  const Card none;
  const SdCardFontRegistry empty(none.roots, 3);
  EXPECT_EQ(0, empty.outlineCount());
  EXPECT_STREQ("", empty.outlineName(0));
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

// A heap of `bytes` for what the test allocates from here on.
struct SmallHeap {
  static inline size_t end = 0;
  explicit SmallHeap(const size_t bytes) {
    end = heapBytesHeld + bytes;
    g_hostFreeHeapNow = [] { return end > heapBytesHeld ? end - heapBytesHeld : 0; };
  }
  ~SmallHeap() { g_hostFreeHeapNow = nullptr; }
};

}  // namespace

// Settings and the reader menu read the names. 110 families were as many as an X3 had the memory to read whole.
TEST(RegistryManyFamilies, TheNamesAreTheFirst128AndOneFamilyIsReadAtATime) {
  size_t peak[2];
  for (const int count : {60, 200}) {
    const Card card;
    fillWithFamilies(card, count);
    const SdCardFontRegistry registry(card.roots, 3);
    const int listed = std::min(count, SdCardFontRegistry::MAX_SD_FAMILIES);
    const size_t walk = walkPeak(card.roots[0]);
    peak[count == 200] = peakOf([&registry] { registry.nameCount(); }) - walk;
    ASSERT_EQ(listed, registry.nameCount());
    for (int i = 0; i < listed; ++i) EXPECT_EQ(numbered(i), registry.name(static_cast<uint8_t>(i)));
    EXPECT_EQ(count > listed, registry.leavesOut());
  }
  EXPECT_LT(peak[0], 6000u);
  EXPECT_LT(peak[1], 9000u) << "names alone, whatever the card holds";
}

// The names' room is taken at boot, where it splits no larger block. Names that fit are written into it at every read;
// more of them bring their own.
TEST(RegistryManyFamilies, TheNamesStayInTheRoomTakenAtBootWhileTheyFit) {
  const Card card;
  fillWithFamilies(card, 40);
  SdCardFontRegistry registry(card.roots, 3);
  registry.reserveNames(512, 64);
  ASSERT_EQ(40, registry.nameCount());
  const char* const room = registry.name(0);
  card.add(0, "Added", "Added_12.cpfont");
  registry.discover();
  EXPECT_STREQ("Added", registry.name(0));
  EXPECT_TRUE(registry.name(1) >= room && registry.name(1) < room + 512);

  for (int i = 40; i < 100; ++i) card.add(0, numbered(i), numbered(i) + "_12.cpfont");
  registry.discover();
  ASSERT_EQ(101, registry.nameCount());
  for (int i = 0; i < 100; ++i) EXPECT_EQ(numbered(i), registry.name(static_cast<uint8_t>(i + 1)));
}

TEST(RegistryManyFamilies, AFolderWithoutAFontIsNotAFamilyLeftOut) {
  const Card card;
  fillWithFamilies(card, SdCardFontRegistry::MAX_SD_FAMILIES);
  card.add(0, "Zero", "readme.txt");
  const SdCardFontRegistry registry(card.roots, 3);
  EXPECT_EQ(SdCardFontRegistry::MAX_SD_FAMILIES, registry.nameCount());
  EXPECT_FALSE(registry.leavesOut());
  card.add(1, "Zilla", "Zilla_12.cpfont");
  const SdCardFontRegistry again(card.roots, 3);
  EXPECT_EQ(-1, again.nameIndex("Zilla"));
  EXPECT_TRUE(again.leavesOut());
  SdCardFontFamilyInfo family;
  EXPECT_EQ(HalStorage::Found::Yes, again.findOnCard("Zilla", family)) << "a font chosen before is still drawn";
}

TEST(RegistryManyFamilies, AFamilyOfTwoRootsIsNamedOnce) {
  const Card card;
  fillWithFamilies(card, 130);
  card.add(1, numbered(5), numbered(5) + "_10.cpfont");
  card.add(1, numbered(129), numbered(129) + "_10.cpfont");
  const SdCardFontRegistry registry(card.roots, 3);
  ASSERT_EQ(SdCardFontRegistry::MAX_SD_FAMILIES, registry.nameCount());
  EXPECT_EQ(numbered(6), registry.name(6));
  ASSERT_EQ(SdCardFontRegistry::MAX_SD_FAMILIES, registry.getFamilyCount());
  EXPECT_EQ(4u, registry.getFamilies()[5].files.size()) << "the primary root's";
}

// The web's font list is written from this, one family at a time.
TEST(RegistryManyFamilies, EachNamedFamilyIsVisitedOnceWithItsFiles) {
  const Card card;
  fill(card);
  const SdCardFontRegistry registry(card.roots, 3);
  struct Visited {
    const SdCardFontRegistry& registry;
    std::vector<std::string> names;
  } visited{registry, {}};
  registry.forEachFamily(
      [](void* ctx, const SdCardFontFamilyInfo& family) {
        Visited& visited = *static_cast<Visited*>(ctx);
        SdCardFontFamilyInfo alone;
        EXPECT_EQ(HalStorage::Found::Yes, visited.registry.findOnCard(family.name.c_str(), alone));
        EXPECT_EQ(alone.filesKey(), family.filesKey()) << family.name;
        visited.names.push_back(family.name);
      },
      &visited);
  EXPECT_FALSE(registry.listed());
  std::sort(visited.names.begin(), visited.names.end());
  ASSERT_EQ(registry.nameCount(), visited.names.size());
  for (uint8_t i = 0; i < registry.nameCount(); ++i) EXPECT_EQ(registry.name(i), visited.names[i]);
}

// The names read in a book with an outline font hold every family; the list read later in Settings lacks one that is
// too large for the font area. The font picker showed each row after it in its neighbour's font.
TEST(RegistryOnDemand, AFamilyTheListLacksShiftsNoOther) {
  const Card card;
  fill(card);
  SdCardFontRegistry registry(card.roots, 3);
  registry.setTtfFits([](const uint32_t*, const uint32_t*, uint8_t) { return true; });
  ASSERT_EQ(5, registry.nameCount());
  registry.setTtfFits([](const uint32_t*, const uint32_t*, uint8_t) { return false; });
  ASSERT_EQ(4, registry.getFamilyCount());
  for (uint8_t i = 0; i < registry.nameCount(); ++i) {
    const std::string name = registry.name(i);
    const SdCardFontFamilyInfo* const family = registry.findFamily(name);
    if (name == "Literata") {
      EXPECT_EQ(nullptr, family);
    } else {
      ASSERT_NE(nullptr, family) << name;
      EXPECT_EQ(name, family->name);
    }
  }
  EXPECT_NE(registry.getFamilies()[1].name, registry.name(1)) << "the place in the list says nothing";
  EXPECT_FALSE(registry.wholeList());
}

// The list with the families' files takes about 0.5 KB each. It stops where the heap gets low, and stays the start of
// the names.
TEST(RegistryManyFamilies, TheListStopsBeforeTheHeapEnds) {
  const Card card;
  fillWithFamilies(card, 120);
  SdCardFontRegistry registry(card.roots, 3);
  ASSERT_EQ(120, registry.nameCount());
  const SmallHeap heap(40 * 1024);
  const size_t before = heapBytesPeak = heapBytesHeld;
  const auto& families = registry.getFamilies();
  EXPECT_GT(families.size(), 10u);
  EXPECT_LT(families.size(), 120u);
  EXPECT_LT(heapBytesPeak - before, 30u * 1024);
  for (size_t i = 0; i < families.size(); ++i) EXPECT_EQ(families[i].name, registry.name(static_cast<uint8_t>(i)));
  EXPECT_FALSE(registry.wholeList());
  EXPECT_FALSE(registry.leavesOut()) << "every family can still be chosen by name";
}

// Too little heap even for the names: the first of them are kept, and the list is said to be cut.
TEST(RegistryManyFamilies, NamesThatDoNotFitAreTheLastOnes) {
  const Card card;
  fillWithFamilies(card, 100);
  const SdCardFontRegistry registry(card.roots, 3);
  const HostLargestFreeBlock block(400);
  const uint8_t count = registry.nameCount();
  EXPECT_GT(count, 10);
  EXPECT_LT(count, 100);
  for (uint8_t i = 0; i < count; ++i) EXPECT_EQ(numbered(i), registry.name(i));
  EXPECT_TRUE(registry.leavesOut());
}

// A copy of a whole collection in one folder: one family, made of the few files that serve its styles.
TEST(RegistryManyFamilies, AFolderOfHundredsOfFontFilesHoldsOnlyTheCandidates) {
  size_t peak[2];
  std::string chosen[2];
  for (const int count : {20, 300}) {
    const Card card;
    const std::vector<uint8_t> font = outlineFont();
    for (int i = 0; i < count; ++i) card.add(0, "All", numbered(i) + ".ttf", font);
    const SdCardFontRegistry registry(card.roots, 3);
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
