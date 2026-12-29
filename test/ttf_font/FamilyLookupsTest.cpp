// The families a book asks for by name (SdCardFamilyLookups). One that the card could not be read for is not one that
// is not there: kept as that, the built-in font drew the book until a restart, and its chapters were laid out anew.
#include <HalStorage.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "SdCardFamilyLookups.h"
#include "TtfBuilder.h"
#include "TtfTestUtil.h"

namespace {

namespace fs = std::filesystem;

struct Card {
  fs::path dir;
  std::string rootPaths[2];
  const char* roots[2] = {};
  Card() {
    dir = fs::temp_directory_path() / ("family_lookups_" + std::to_string(static_cast<long>(getpid())) + "_" +
                                       testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(dir);
    for (int r = 0; r < 2; ++r) {
      rootPaths[r] = (dir / ("root" + std::to_string(r))).string();
      fs::create_directories(rootPaths[r]);
      roots[r] = rootPaths[r].c_str();
    }
  }
  ~Card() {
    readsAgain();
    fs::remove_all(dir);
  }
  std::string folder(const int root, const std::string& family) const { return rootPaths[root] + "/" + family; }
  void add(const int root, const std::string& family, const std::string& file,
           const std::vector<uint8_t>& bytes = {1, 2, 3}) const {
    fs::create_directories(folder(root, family));
    std::ofstream out(fs::path(folder(root, family)) / file, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  }
  static void readsAgain() {
    HalFile::cutListings.clear();
    HalFile::failReadIn = -1;
    HalFile::failReadInTimes = 1;
    HalStorage::failLookupsOf.clear();
    HalStorage::failReadOpensOf.clear();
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

using Found = HalStorage::Found;

}  // namespace

TEST(FamilyLookups, AFamilyIsReadOnceAndAMissingOneIsNotLookedForAgain) {
  const Card card;
  card.add(0, "Bitter", "Bitter_12.cpfont");
  const SdCardFontRegistry registry(card.roots, 2);
  SdCardFamilyLookups lookups(registry);
  const SdCardFontFamilyInfo* const bitter = lookups.find("Bitter");
  ASSERT_NE(nullptr, bitter);
  EXPECT_EQ(nullptr, lookups.find("Missing"));
  lookups.release();  // the next screen: both are known still
  const size_t opened = HalFile::folderOpens;
  EXPECT_EQ(bitter, lookups.find("Bitter"));
  EXPECT_EQ(nullptr, lookups.find("Missing"));
  EXPECT_EQ(opened, HalFile::folderOpens);
}

// More names than a book asks for, as when one font after another is tried in it: each is found and stays where it is,
// and the next screen lets them go.
TEST(FamilyLookups, MoreNamesThanABookAsksForGoAtTheNextScreen) {
  const Card card;
  std::vector<std::string> names;
  for (int i = 0; i < 20; ++i) {
    names.push_back("Font" + std::to_string(i));
    card.add(0, names.back(), names.back() + "_12.cpfont");
  }
  const SdCardFontRegistry registry(card.roots, 2);
  SdCardFamilyLookups lookups(registry);
  std::vector<const SdCardFontFamilyInfo*> found;
  for (const std::string& name : names) {
    found.push_back(lookups.find(name.c_str()));
    ASSERT_NE(nullptr, found.back()) << name;
    if (found.size() == SdCardFamilyLookups::kKept) {
      lookups.release();
      EXPECT_EQ(SdCardFamilyLookups::kKept, lookups.count()) << "a book's names outlast a screen";
    }
  }
  const size_t opened = HalFile::folderOpens;
  for (size_t i = 0; i < names.size(); ++i) {
    EXPECT_EQ(found[i], lookups.find(names[i].c_str()));
    EXPECT_EQ(names[i], found[i]->name);
  }
  EXPECT_EQ(opened, HalFile::folderOpens);
  EXPECT_EQ(20, lookups.count());
  lookups.release();
  EXPECT_EQ(0, lookups.count());
  EXPECT_NE(nullptr, lookups.find("Font7"));
}

// An install says that the card has changed: each family is read again, and one that is as it was takes no more memory.
TEST(FamilyLookups, AnInstallIsSeenAtOnceAndLeavesTheFamilyInUse) {
  const Card card;
  card.add(0, "Bitter", "Bitter_12.cpfont");
  card.add(0, "Literata", "Literata_12.cpfont");
  SdCardFontRegistry registry(card.roots, 2);
  SdCardFamilyLookups lookups(registry);
  const SdCardFontFamilyInfo* const bitter = lookups.find("Bitter");
  const SdCardFontFamilyInfo* const literata = lookups.find("Literata");
  ASSERT_NE(nullptr, bitter);
  EXPECT_EQ(nullptr, lookups.find("Added"));
  ASSERT_EQ(3, lookups.count());

  card.add(0, "Added", "Added_12.cpfont");
  card.add(0, "Bitter", "Bitter_14.cpfont");
  for (int install = 0; install < 10; ++install) {
    registry.discover();
    EXPECT_EQ(literata, lookups.find("Literata"));
    ASSERT_NE(nullptr, lookups.find("Added"));
    ASSERT_NE(nullptr, lookups.find("Bitter"));
    EXPECT_EQ(2u, lookups.find("Bitter")->files.size());
    EXPECT_EQ(1u, bitter->files.size()) << "whoever holds it still can";
  }
  EXPECT_EQ(5, lookups.count()) << "the two that changed, once more each";

  registry.discover();
  lookups.release();
  EXPECT_EQ(0, lookups.count()) << "read before the last install";
}

// Every way the card can fail under a lookup, for as long as it lasts: not the family, and asked again at the next
// screen.
TEST(FamilyLookups, AFamilyTheCardCouldNotBeReadForIsAskedForAgain) {
  struct Fault {
    const char* what;
    const char* family;
    void (*raise)(const Card& card);
  };
  const Fault faults[] = {
      {"the fonts folder's listing", "Bitter", [](const Card& c) { HalFile::cutListings[c.rootPaths[0]] = 0; }},
      {"the family's listing, before a file", "Bitter",
       [](const Card& c) { HalFile::cutListings[c.folder(0, "Bitter")] = 0; }},
      {"the family's listing, after its first file", "Bitter",
       [](const Card& c) { HalFile::cutListings[c.folder(0, "Bitter")] = 1; }},
      {"the open of an outline file", "Literata",
       [](const Card& c) { HalStorage::failReadOpensOf = c.folder(0, "Literata") + "/Literata-Regular.ttf"; }},
      {"a read of an outline file", "Literata",
       [](const Card&) {
         HalFile::failReadIn = 1;
         HalFile::failReadInTimes = 1000;
       }},
  };
  for (const Fault& fault : faults) {
    SCOPED_TRACE(fault.what);
    const Card card;
    card.add(0, "Bitter", "Bitter_12.cpfont");
    card.add(0, "Bitter", "Bitter_14.cpfont");
    card.add(0, "Literata", "Literata-Regular.ttf", outlineFont());
    const SdCardFontRegistry registry(card.roots, 2);
    SdCardFamilyLookups lookups(registry);
    fault.raise(card);
    SdCardFontFamilyInfo alone;
    EXPECT_EQ(Found::Unknown, registry.findOnCard(fault.family, alone));
    EXPECT_TRUE(alone.files.empty()) << "half a family";
    EXPECT_EQ(nullptr, lookups.find(fault.family));
    EXPECT_TRUE(lookups.unread());
    // On one screen the answer stands, or a page laid out on a failing card would wait for it at every word.
    const size_t opened = HalFile::folderOpens;
    EXPECT_EQ(nullptr, lookups.find(fault.family));
    EXPECT_EQ(opened, HalFile::folderOpens);
    Card::readsAgain();
    lookups.release();
    EXPECT_FALSE(lookups.unread());
    const SdCardFontFamilyInfo* const family = lookups.find(fault.family);
    ASSERT_NE(nullptr, family) << "the font is lost until a restart";
    EXPECT_EQ(fault.family[0] == 'B' ? 2u : 1u, family->files.size());
  }
}

// One failed read, and the next goes through: the book opens in its font at once.
TEST(FamilyLookups, OneFailedReadCostsNoFont) {
  const Card card;
  card.add(0, "Literata", "Literata-Regular.ttf", outlineFont());
  const SdCardFontRegistry registry(card.roots, 2);
  const SdCardFamilyLookups lookups(registry);
  HalFile::failReadIn = 1;
  EXPECT_NE(nullptr, lookups.find("Literata"));
  EXPECT_FALSE(lookups.unread());
}

// A folder of a later root serves only where the card said that the first has none.
TEST(FamilyLookups, ARootThatCouldNotBeReadIsNotOneWithoutTheFamily) {
  const Card card;
  card.add(0, "Shared", "Shared_10.cpfont");
  card.add(1, "Shared", "Shared_12.cpfont");
  const SdCardFontRegistry registry(card.roots, 2);
  SdCardFontFamilyInfo family;
  HalFile::cutListings[card.rootPaths[0]] = 0;
  EXPECT_EQ(Found::Unknown, registry.findOnCard("Shared", family));
  Card::readsAgain();
  EXPECT_EQ(Found::Yes, registry.findOnCard("Shared", family));
  EXPECT_EQ(10, family.files.front().pointSize);
}

TEST(FamilyLookups, ARootThatIsNotThereIsNoCardError) {
  const Card card;
  card.add(1, "Bitter", "Bitter_12.cpfont");
  fs::remove_all(card.rootPaths[0]);
  const SdCardFontRegistry registry(card.roots, 2);
  SdCardFontFamilyInfo family;
  EXPECT_EQ(Found::Yes, registry.findOnCard("Bitter", family));
  EXPECT_EQ(Found::No, registry.findOnCard("Missing", family));
  HalStorage::failLookupsOf = card.rootPaths[0];
  EXPECT_EQ(Found::Unknown, registry.findOnCard("Missing", family));
}

// The names are kept from one screen to the next, so names from half a listing would hide fonts until a restart.
TEST(FamilyLookups, NamesFromACutListingAreReadAgainAtTheNextScreen) {
  const Card card;
  for (const char* name : {"Aaa", "Bbb", "Ccc", "Ddd"}) card.add(0, name, std::string(name) + "_12.cpfont");
  SdCardFontRegistry registry(card.roots, 2);
  HalFile::cutListings[card.rootPaths[0]] = 2;
  EXPECT_EQ(2, registry.nameCount());
  EXPECT_TRUE(registry.mayLackNames());
  Card::readsAgain();
  EXPECT_EQ(2, registry.nameCount()) << "one screen, one answer";
  registry.forgetCutNames();
  EXPECT_EQ(4, registry.nameCount());
  EXPECT_FALSE(registry.mayLackNames());
}
