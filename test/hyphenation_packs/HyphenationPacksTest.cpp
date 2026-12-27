// HyphenationPacks on a board without PSRAM (the X3 and X4): the flash store hands a book's trie out mapped, and where
// it cannot (no MMU pages free for it), the trie is read from the pack on the card, under the same layout key and with
// the same breaks.

#include <gtest/gtest.h>
#include <unistd.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "CrossPointState.h"
#include "Epub/hyphenation/Hyphenator.h"
#include "Epub/hyphenation/LanguageRegistry.h"
#include "FlashFontPartition.h"
#include "HalStorage.h"
#include "HyphenationPacks.h"
#include "LanguageNames.h"
#include "SimFlashArea.h"
#include "SimNorFlash.h"

// HyphenationPacks.cpp keeps the offers the reader declined in the app state; these tests decline none.
CrossPointState CrossPointState::instance;
bool CrossPointState::saveToFile(Copy) const { return true; }

namespace {

namespace fs = std::filesystem;
namespace ffp = FlashFontPartition;

// 512 KB of font area, the 384 KB hyphenation region, the 128 KB language slot.
constexpr uint32_t kAreaBytes = 1024 * 1024;
static_assert(kAreaBytes > ffp::LANG_RESERVED_BYTES + ffp::HYPH_RESERVED_BYTES, "the area holds a hyphenation region");

// The pack of `code` the repo offers for download: assets/sd-fonts/Hyphenation-<Language>/hyph-<code>.cphyph.
fs::path hostedPack(const char* code) {
  const std::string name = std::string("hyph-") + code + ".cphyph";
  for (const auto& dir : fs::directory_iterator(HYPHENATION_PACK_DIR)) {
    if (dir.is_directory() && fs::exists(dir.path() / name)) return dir.path() / name;
  }
  ADD_FAILURE() << "no hosted pack " << name;
  return {};
}

std::vector<std::string> germanWords() {
  std::vector<std::string> words;
  std::ifstream in(std::string(HYPHENATION_RESOURCES_DIR) + "/german_hyphenation_tests.txt");
  std::string line;
  while (std::getline(in, line) && words.size() < 400) {
    if (line.empty() || line[0] == '#') continue;
    words.push_back(line.substr(0, line.find('|')));
  }
  return words;
}

// Each word's break offsets, as the open book's hyphenator finds them.
std::vector<std::vector<size_t>> breaksOf(const std::vector<std::string>& words) {
  Hyphenator::setLanguageHyphenator(Hyphenator::forLanguage("de"));
  std::vector<std::vector<size_t>> out;
  for (const auto& word : words) {
    std::vector<size_t> offsets;
    for (const auto& b : Hyphenator::breakOffsets(word, false)) offsets.push_back(b.byteOffset);
    out.push_back(std::move(offsets));
  }
  Hyphenator::setLanguageHyphenator(nullptr);
  return out;
}

class HyphenationPacksTest : public ::testing::Test {
 protected:
  void SetUp() override {
    root = fs::temp_directory_path() / ("hyphenation-packs-" + std::to_string(getpid()));
    fs::remove_all(root);
    fs::create_directories(root / ".crosspoint/hyphenation");
    fs::copy_file(hostedPack("de"), root / ".crosspoint/hyphenation/hyph-de.cphyph");
    Storage.root = root.string();
    sim_area::use(&area);
    HyphenationPacks::begin();
  }
  void TearDown() override {
    HyphenationPacks::bookClosed();
    Hyphenator::setLanguageHyphenator(nullptr);
    EXPECT_EQ(0u, area.mappings()) << "a book's close unmaps every trie";
    sim_area::use(nullptr);
    Storage.root.clear();
    fs::remove_all(root);
  }

  // A German book opens: the store copies the card's pack if it lacks it, and the book's sections ask for the trie.
  void openGermanBook() { HyphenationPacks::prepareForBook("de", nullptr); }

  fs::path root;
  SimNorFlash area{kAreaBytes};
};

// The X4 once had 3 MMU pages free beside a TTF family's glyph store, and German's trie needs 4: its chapters were laid
// out without hyphenation (the layout key of no patterns), and cached so.
TEST_F(HyphenationPacksTest, ATrieWithNoPagesToMapIsReadFromTheCard) {
  openGermanBook();
  const std::vector<std::string> words = germanWords();
  ASSERT_GT(words.size(), 100u);
  const uint32_t freeBefore = area.freeMapPages();
  const uint32_t storeKey = Hyphenator::layoutKey("de", true);
  const uint32_t trieMapPages = freeBefore - area.freeMapPages();
  ASSERT_GT(trieMapPages, 1u) << "the store hands the trie out mapped";
  ASSERT_NE(storeKey, kNoPatternsLayoutKey);
  const auto storeBreaks = breaksOf(words);
  HyphenationPacks::bookClosed();

  // The next book in German finds one page too few.
  area.setFreePages(trieMapPages - 1);
  openGermanBook();
  HalFile::reads = 0;
  EXPECT_EQ(Hyphenator::layoutKey("de", true), storeKey) << "the sections cached from the store stay valid";
  EXPECT_EQ(0u, area.mappings()) << "nothing of the store is mapped";
  EXPECT_EQ(breaksOf(words), storeBreaks);
  EXPECT_GT(HalFile::reads, 0u) << "the breaks came from the pack on the card";
}

// The card stands in for the store only until the book closes: the next book open maps the stored trie again.
TEST_F(HyphenationPacksTest, TheNextBookOpenTriesTheStoreAgain) {
  openGermanBook();
  const uint32_t freeBefore = area.freeMapPages();
  const uint32_t storeKey = Hyphenator::layoutKey("de", true);
  const uint32_t trieMapPages = freeBefore - area.freeMapPages();
  HyphenationPacks::bookClosed();

  area.setFreePages(trieMapPages - 1);
  openGermanBook();
  EXPECT_EQ(Hyphenator::layoutKey("de", true), storeKey);
  EXPECT_EQ(0u, area.mappings());
  HyphenationPacks::bookClosed();

  area.setFreePages(trieMapPages);
  openGermanBook();
  EXPECT_EQ(Hyphenator::layoutKey("de", true), storeKey);
  EXPECT_EQ(1u, area.mappings()) << "the trie is mapped from the store again";
}

// An update of the pack moves the old one aside first. After a power cut before the new one is in place that is the
// only copy.
TEST_F(HyphenationPacksTest, APackThatACutUpdateSetAsideIsFoundAgain) {
  const fs::path pack = root / ".crosspoint/hyphenation/hyph-de.cphyph";
  fs::rename(pack, pack.string() + ".old");
  openGermanBook();
  EXPECT_NE(Hyphenator::layoutKey("de", true), kNoPatternsLayoutKey);
  EXPECT_TRUE(fs::exists(pack));
}

// The offer of a pack names its language.
TEST(HyphenationPackNames, EveryPackLanguageHasAName) {
  for (const LanguageEntry& entry : getLanguageEntries()) {
    if (entry.builtIn) continue;
    EXPECT_STRNE(LanguageNames::languageName(entry.primaryTag), entry.primaryTag);
  }
}

// A pack taken off the card stops hyphenating its books, though the flash store still holds its trie: for every
// language of the table, the ones past the 32nd too.
TEST_F(HyphenationPacksTest, APackTakenOffTheCardStopsHyphenatingWhateverTheLanguage) {
  size_t checked = 0;
  for (const LanguageEntry& entry : getLanguageEntries()) {
    if (entry.builtIn) continue;
    SCOPED_TRACE(entry.cliName);
    const char* code = entry.primaryTag;
    const fs::path pack = root / ".crosspoint/hyphenation" / (std::string("hyph-") + code + ".cphyph");
    fs::copy_file(hostedPack(code), pack, fs::copy_options::overwrite_existing);
    HyphenationPacks::prepareForBook(code, nullptr);
    EXPECT_NE(Hyphenator::layoutKey(code, true), kNoPatternsLayoutKey);
    fs::remove(pack);
    HyphenationPacks::packRemoved(code);
    EXPECT_EQ(Hyphenator::layoutKey(code, true), kNoPatternsLayoutKey);
    ++checked;
  }
  EXPECT_GT(checked, 31u);
}

}  // namespace
