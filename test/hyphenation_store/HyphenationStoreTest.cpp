// The hyphenation pack path: a pack read from the card, copied into the flash store, mapped, and hyphenating
// exactly as the trie compiled into the image did.

#include <esp_rom_crc.h>
#include <gtest/gtest.h>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "SimNorFlash.h"
#include "lib/Epub/Epub/hyphenation/HyphenationCommon.h"
#include "lib/Epub/Epub/hyphenation/HyphenationPack.h"
#include "lib/Epub/Epub/hyphenation/HyphenationStore.h"
#include "lib/Epub/Epub/hyphenation/Hyphenator.h"
#include "lib/Epub/Epub/hyphenation/LanguageHyphenator.h"
#include "lib/Epub/Epub/hyphenation/LanguageRegistry.h"
// The reference: the tries as they were compiled in. This target builds the registry without them.
#include "lib/Epub/Epub/hyphenation/generated/hyph-de.trie.h"
#include "lib/Epub/Epub/hyphenation/generated/hyph-es.trie.h"
#include "lib/Epub/Epub/hyphenation/generated/hyph-fr.trie.h"
#include "lib/Epub/Epub/hyphenation/generated/hyph-it.trie.h"
#include "lib/Epub/Epub/hyphenation/generated/hyph-pl.trie.h"
#include "lib/Epub/Epub/hyphenation/generated/hyph-pt.trie.h"
#include "lib/Epub/Epub/hyphenation/generated/hyph-ru.trie.h"
#include "lib/Epub/Epub/hyphenation/generated/hyph-sv.trie.h"
#include "lib/Epub/Epub/hyphenation/generated/hyph-uk.trie.h"

namespace {

struct Builtin {
  const char* code;
  const SerializedHyphenationPatterns* patterns;
  bool cyrillic;
  const char* testWords;  // in test/hyphenation_eval/resources, null when there is none
};

const Builtin kBuiltins[] = {
    {"de", &de_patterns, false, "german_hyphenation_tests.txt"},
    {"es", &es_patterns, false, "spanish_hyphenation_tests.txt"},
    {"fr", &fr_patterns, false, "french_hyphenation_tests.txt"},
    {"it", &it_patterns, false, "italian_hyphenation_tests.txt"},
    {"pl", &pl_patterns, false, "polish_hyphenation_tests.txt"},
    {"pt", &pt_patterns, false, "portuguese_hyphenation_tests.txt"},
    {"ru", &ru_patterns, true, "russian_hyphenation_tests.txt"},
    {"sv", &sv_patterns, false, "swedish_hyphenation_tests.txt"},
    {"uk", &uk_patterns, true, nullptr},
};

constexpr uint32_t kRegionBytes = 384 * 1024;

std::vector<uint8_t> packOf(const char* code, const SerializedHyphenationPatterns& p) {
  hyphpack::Header h;
  h.code[0] = code[0];
  h.code[1] = code[1];
  h.minPrefix = 2;
  h.minSuffix = 2;
  h.rootOffset = static_cast<uint32_t>(p.rootOffset);
  h.payloadSize = static_cast<uint32_t>(p.size);
  h.crc32 = esp_rom_crc32_le(0, p.data, static_cast<uint32_t>(p.size));
  std::vector<uint8_t> out(hyphpack::kHeaderBytes);
  hyphpack::writeHeader(h, out.data());
  out.insert(out.end(), p.data, p.data + p.size);
  return out;
}

std::vector<uint8_t> readFile(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

// The pack of `code` the repo offers for download: assets/sd-fonts/Hyphenation-<Language>/hyph-<code>.cphyph.
std::vector<uint8_t> hostedPack(const char* code) {
  const std::string name = std::string("hyph-") + code + ".cphyph";
  for (const auto& dir : std::filesystem::directory_iterator(HYPHENATION_PACK_DIR)) {
    if (dir.is_directory() && dir.path().filename().string().rfind("Hyphenation-", 0) == 0 &&
        std::filesystem::exists(dir.path() / name)) {
      return readFile((dir.path() / name).string());
    }
  }
  ADD_FAILURE() << "no hosted pack " << name;
  return {};
}

class BufferSource final : public HyphenationPackSource {
 public:
  explicit BufferSource(std::vector<uint8_t> bytes) : bytes_(std::move(bytes)) {}
  uint32_t size() const override { return static_cast<uint32_t>(bytes_.size()); }
  bool read(const uint32_t offset, void* dst, const uint32_t len) override {
    if (offset > bytes_.size() || len > bytes_.size() - offset) return false;
    std::memcpy(dst, bytes_.data() + offset, len);
    return true;
  }
  std::vector<uint8_t>& bytes() { return bytes_; }

 private:
  std::vector<uint8_t> bytes_;
};

HyphenationStore::Fill fillFrom(HyphenationStore& store, std::vector<uint8_t> pack, const bool mayDrop = true) {
  BufferSource src(std::move(pack));
  hyphpack::Header h;
  if (!readPackHeader(src, h)) return HyphenationStore::Fill::BadSource;
  uint8_t scratch[1024];
  return store.fill(src, h, scratch, sizeof(scratch), mayDrop);
}

const Builtin& builtin(const char* code) {
  for (const auto& b : kBuiltins) {
    if (std::strcmp(b.code, code) == 0) return b;
  }
  ADD_FAILURE() << "no built-in trie " << code;
  return kBuiltins[0];
}

// The words of a hyphenation_eval resource file.
std::vector<std::string> testWords(const char* file) {
  std::vector<std::string> words;
  std::ifstream in(std::string(HYPHENATION_RESOURCES_DIR) + "/" + file);
  std::string line;
  while (std::getline(in, line)) {
    if (line.empty() || line[0] == '#') continue;
    words.push_back(line.substr(0, line.find('|')));
  }
  return words;
}

// The registry's provider for these tests: the store the test filled.
HyphenationStore* gStore = nullptr;
bool storeProvider(const char* code, SerializedHyphenationPatterns& out, uint32_t& crc32) {
  return gStore && gStore->map(code, out, &crc32);
}

class ProviderScope {
 public:
  explicit ProviderScope(HyphenationStore& store) {
    forgetPackPatterns();
    gStore = &store;
    setHyphenationPatternProvider(storeProvider);
  }
  ~ProviderScope() {
    forgetPackPatterns();
    setHyphenationPatternProvider(nullptr);
    gStore = nullptr;
    Hyphenator::setLanguageHyphenator(nullptr);
  }
};

std::string describe(const std::vector<Hyphenator::BreakInfo>& breaks) {
  std::ostringstream s;
  for (const auto& b : breaks) s << b.byteOffset << (b.requiresInsertedHyphen ? "+ " : " ");
  return s.str();
}

}  // namespace

TEST(HyphenationPack, HeaderRoundTripsAndRefusesWhatItDoesNotRead) {
  hyphpack::Header h;
  h.code[0] = 'd';
  h.code[1] = 'e';
  h.minPrefix = 2;
  h.minSuffix = 2;
  h.rootOffset = 0x32542;
  h.payloadSize = 206259;
  h.crc32 = 0xDEADBEEF;
  uint8_t bytes[hyphpack::kHeaderBytes];
  hyphpack::writeHeader(h, bytes);
  hyphpack::Header back;
  ASSERT_TRUE(hyphpack::parseHeader(bytes, back));
  EXPECT_STREQ(back.code, "de");
  EXPECT_EQ(back.rootOffset, h.rootOffset);
  EXPECT_EQ(back.payloadSize, h.payloadSize);
  EXPECT_EQ(back.crc32, h.crc32);

  auto refused = [&](const size_t at, const uint8_t value) {
    uint8_t copy[hyphpack::kHeaderBytes];
    std::memcpy(copy, bytes, sizeof(copy));
    copy[at] = value;
    hyphpack::Header out;
    return !hyphpack::parseHeader(copy, out);
  };
  EXPECT_TRUE(refused(0, 'X'));    // magic
  EXPECT_TRUE(refused(4, 2));      // version
  EXPECT_TRUE(refused(5, 'D'));    // code not lowercase
  EXPECT_TRUE(refused(9, 1));      // flags
  EXPECT_TRUE(refused(10, 1));     // reserved
  EXPECT_TRUE(refused(15, 0x7F));  // root offset past the payload
  EXPECT_TRUE(refused(19, 0x7F));  // payload past the limit
}

// The packs scripts/build_hyphenation_packs.py writes hold exactly the tries that were compiled in.
// The packs the repo hosts, as scripts/build_hyphenation_packs.py wrote them: exactly the tries once compiled in.
TEST(HyphenationPack, HostedPacksHoldTheBuiltInTries) {
  for (const auto& b : kBuiltins) {
    SCOPED_TRACE(b.code);
    EXPECT_EQ(hostedPack(b.code), packOf(b.code, *b.patterns));
  }
}

TEST(HyphenationStore, StoresMapsAndKnowsWhatItHolds) {
  SimNorFlash flash(kRegionBytes);
  HyphenationStore store(flash);
  ASSERT_TRUE(store.mount());
  EXPECT_EQ(store.count(), 0);

  EXPECT_EQ(fillFrom(store, packOf("de", de_patterns)), HyphenationStore::Fill::Stored);
  EXPECT_EQ(fillFrom(store, packOf("de", de_patterns)), HyphenationStore::Fill::Unchanged);
  EXPECT_EQ(store.count(), 1);

  SerializedHyphenationPatterns mapped{};
  ASSERT_TRUE(store.map("de", mapped));
  ASSERT_EQ(mapped.size, de_patterns.size);
  EXPECT_EQ(mapped.rootOffset, de_patterns.rootOffset);
  EXPECT_EQ(std::memcmp(mapped.data, de_patterns.data, mapped.size), 0);
  // German's 206,259 B start the 64 KB-aligned region (the headers are at its end): four MMU pages.
  EXPECT_EQ(flash.freeMapPages(), 32u - 4u);
  EXPECT_FALSE(store.map("fr", mapped));

  // A reboot finds the same.
  flash.powerCycle();
  HyphenationStore again(flash);
  ASSERT_TRUE(again.mount());
  HyphenationStore::Entry e;
  ASSERT_TRUE(again.find("de", e));
  EXPECT_EQ(e.size, de_patterns.size);
  EXPECT_EQ(e.offset, 0u);
  EXPECT_EQ(flash.violations(), 0u);
  EXPECT_EQ(flash.reprograms(), 0u);
}

// The pages the TTF glyph store leaves free for a book's trie (HyphenationPacks::triePagesToKeep()): those of the
// largest trie held, counted as map() pays them.
TEST(HyphenationStore, KnowsTheMapPagesOfItsLargestTrie) {
  SimNorFlash flash(kRegionBytes);
  HyphenationStore store(flash);
  ASSERT_TRUE(store.mount());
  EXPECT_EQ(store.largestMapPages(), 0u);
  ASSERT_EQ(fillFrom(store, packOf("pt", pt_patterns)), HyphenationStore::Fill::Stored);
  EXPECT_EQ(store.largestMapPages(), 1u);
  ASSERT_EQ(fillFrom(store, packOf("de", de_patterns)), HyphenationStore::Fill::Stored);
  EXPECT_EQ(store.largestMapPages(), 4u);
  // What map() takes for it.
  SerializedHyphenationPatterns mapped{};
  const uint32_t before = flash.freeMapPages();
  ASSERT_TRUE(store.map("de", mapped));
  EXPECT_EQ(before - flash.freeMapPages(), store.largestMapPages());
  store.unmapAll();
}

TEST(HyphenationStore, RefusesAPackWhosePayloadFailsItsCrc) {
  SimNorFlash flash(kRegionBytes);
  HyphenationStore store(flash);
  ASSERT_TRUE(store.mount());
  auto pack = packOf("fr", fr_patterns);
  pack[hyphpack::kHeaderBytes + 100] ^= 0x01;
  EXPECT_EQ(fillFrom(store, pack), HyphenationStore::Fill::BadSource);
  EXPECT_EQ(store.count(), 0);
}

// Every built-in language at once: 323 KB of tries in a 384 KB region.
TEST(HyphenationStore, HoldsEveryLanguageThatWasBuiltIn) {
  SimNorFlash flash(kRegionBytes);
  HyphenationStore store(flash);
  ASSERT_TRUE(store.mount());
  for (const auto& b : kBuiltins) {
    EXPECT_EQ(fillFrom(store, packOf(b.code, *b.patterns)), HyphenationStore::Fill::Stored) << b.code;
  }
  EXPECT_EQ(store.count(), 9);
  for (const auto& b : kBuiltins) {
    HyphenationStore::Entry e;
    EXPECT_TRUE(store.find(b.code, e)) << b.code;
  }
}

TEST(HyphenationStore, DropsTheOldestWhenThereIsNoRoom) {
  // 256 KB: German (51 sectors) and Russian (9) fill 60 of the 62 payload sectors; Swedish (6) needs room.
  SimNorFlash flash(256 * 1024);
  HyphenationStore store(flash);
  ASSERT_TRUE(store.mount());
  ASSERT_EQ(fillFrom(store, packOf("de", de_patterns)), HyphenationStore::Fill::Stored);
  ASSERT_EQ(fillFrom(store, packOf("ru", ru_patterns)), HyphenationStore::Fill::Stored);
  ASSERT_EQ(fillFrom(store, packOf("sv", sv_patterns)), HyphenationStore::Fill::Stored);
  HyphenationStore::Entry e;
  EXPECT_FALSE(store.find("de", e));
  EXPECT_TRUE(store.find("ru", e));
  EXPECT_TRUE(store.find("sv", e));
  SerializedHyphenationPatterns mapped{};
  ASSERT_TRUE(store.map("sv", mapped));
  EXPECT_EQ(std::memcmp(mapped.data, sv_patterns.data, mapped.size), 0);
  ASSERT_TRUE(store.map("ru", mapped));
  EXPECT_EQ(std::memcmp(mapped.data, ru_patterns.data, mapped.size), 0);
  EXPECT_EQ(flash.violations(), 0u);
  EXPECT_EQ(flash.reprograms(), 0u);
}

// A pack copied at its download drops no other language: without room beside them it is left for a book open.
TEST(HyphenationStore, ACopyThatMayNotDropLeavesTheStoreAsItWas) {
  SimNorFlash flash(256 * 1024);
  HyphenationStore store(flash);
  ASSERT_TRUE(store.mount());
  ASSERT_EQ(fillFrom(store, packOf("de", de_patterns)), HyphenationStore::Fill::Stored);
  ASSERT_EQ(fillFrom(store, packOf("ru", ru_patterns)), HyphenationStore::Fill::Stored);
  const uint32_t erasesBefore = flash.eraseCalls();
  const uint32_t programsBefore = flash.programCalls();
  EXPECT_EQ(fillFrom(store, packOf("sv", sv_patterns), /*mayDrop=*/false), HyphenationStore::Fill::WouldDrop);
  EXPECT_EQ(flash.eraseCalls(), erasesBefore);
  EXPECT_EQ(flash.programCalls(), programsBefore);
  HyphenationStore::Entry e;
  EXPECT_TRUE(store.find("de", e));
  EXPECT_TRUE(store.find("ru", e));
  EXPECT_FALSE(store.find("sv", e));
  // Room beside them is taken, and a language's own entry is replaced, without leave to drop.
  EXPECT_EQ(fillFrom(store, packOf("it", it_patterns), false), HyphenationStore::Fill::Stored);
  EXPECT_EQ(fillFrom(store, packOf("ru", uk_patterns), false), HyphenationStore::Fill::Stored);
  EXPECT_TRUE(store.find("de", e));
  EXPECT_TRUE(store.find("it", e));
  EXPECT_EQ(flash.violations(), 0u);
}

TEST(HyphenationStore, ReplacesALanguageWithNewBytes) {
  SimNorFlash flash(kRegionBytes);
  HyphenationStore store(flash);
  ASSERT_TRUE(store.mount());
  ASSERT_EQ(fillFrom(store, packOf("it", it_patterns)), HyphenationStore::Fill::Stored);
  // Italian's header with Portuguese's trie under it: other bytes for the same language.
  ASSERT_EQ(fillFrom(store, packOf("it", pt_patterns)), HyphenationStore::Fill::Stored);
  EXPECT_EQ(store.count(), 1);
  SerializedHyphenationPatterns mapped{};
  ASSERT_TRUE(store.map("it", mapped));
  ASSERT_EQ(mapped.size, pt_patterns.size);
  EXPECT_EQ(std::memcmp(mapped.data, pt_patterns.data, mapped.size), 0);
}

// Bytes that changed behind a standing header (another firmware's font cache, written over the region) are never
// handed out.
TEST(HyphenationStore, WithholdsATrieThatChangedBehindItsHeader) {
  SimNorFlash flash(kRegionBytes);
  HyphenationStore store(flash);
  ASSERT_TRUE(store.mount());
  ASSERT_EQ(fillFrom(store, packOf("pl", pl_patterns)), HyphenationStore::Fill::Stored);
  HyphenationStore::Entry e;
  ASSERT_TRUE(store.find("pl", e));
  flash.raw()[e.offset + 1234] &= 0x0F;
  SerializedHyphenationPatterns mapped{};
  EXPECT_FALSE(store.map("pl", mapped));
  // The card's pack puts it right.
  EXPECT_EQ(fillFrom(store, packOf("pl", pl_patterns)), HyphenationStore::Fill::Unchanged);
}

// A power cut anywhere in a fill leaves a store that mounts, maps what it names correctly, and takes the fill again.
TEST(HyphenationStore, PowerCutAnywhereLeavesAWorkingStore) {
  // The step count of a clean fill of German over a store holding Russian, Polish and Swedish, which it drops all
  // three of to find 51 sectors in a row: the eviction header, the erase, the copy, the final header.
  auto prepared = [] {
    auto flash = std::make_unique<SimNorFlash>(256 * 1024);
    HyphenationStore store(*flash);
    EXPECT_TRUE(store.mount());
    EXPECT_EQ(fillFrom(store, packOf("ru", ru_patterns)), HyphenationStore::Fill::Stored);
    EXPECT_EQ(fillFrom(store, packOf("pl", pl_patterns)), HyphenationStore::Fill::Stored);
    EXPECT_EQ(fillFrom(store, packOf("sv", sv_patterns)), HyphenationStore::Fill::Stored);
    return flash;
  };
  uint64_t total = 0;
  {
    auto flash = prepared();
    HyphenationStore store(*flash);
    ASSERT_TRUE(store.mount());
    const uint64_t before = flash->steps();
    ASSERT_EQ(fillFrom(store, packOf("de", de_patterns)), HyphenationStore::Fill::Stored);
    total = flash->steps() - before;
  }
  ASSERT_GT(total, 200000u);

  std::vector<uint64_t> cuts;
  for (uint64_t c = 0; c < total; c += total / 61) cuts.push_back(c);
  for (uint64_t c = 0; c < 120; ++c) cuts.push_back(c);              // the eviction header and the erase
  for (uint64_t c = total - 120; c < total; ++c) cuts.push_back(c);  // the final header
  for (const uint64_t cut : cuts) {
    SCOPED_TRACE(cut);
    auto flash = prepared();
    {
      HyphenationStore store(*flash);
      ASSERT_TRUE(store.mount());
      flash->partialCut(cut % 2 == 1);
      flash->cutAfterSteps(static_cast<int64_t>(cut));
      EXPECT_NE(fillFrom(store, packOf("de", de_patterns)), HyphenationStore::Fill::Stored);
    }
    flash->powerCycle();
    HyphenationStore store(*flash);
    ASSERT_TRUE(store.mount());
    // Whatever it names maps to the right bytes.
    for (uint8_t i = 0; i < store.count(); ++i) {
      HyphenationStore::Entry e;
      ASSERT_TRUE(store.entryAt(i, e));
      SerializedHyphenationPatterns mapped{};
      ASSERT_TRUE(store.map(e.code, mapped)) << e.code;
      const Builtin& b = builtin(e.code);
      ASSERT_EQ(mapped.size, b.patterns->size);
      EXPECT_EQ(std::memcmp(mapped.data, b.patterns->data, mapped.size), 0) << e.code;
      store.unmapAll();
    }
    EXPECT_EQ(fillFrom(store, packOf("de", de_patterns)), HyphenationStore::Fill::Stored);
    SerializedHyphenationPatterns mapped{};
    ASSERT_TRUE(store.map("de", mapped));
    EXPECT_EQ(std::memcmp(mapped.data, de_patterns.data, mapped.size), 0);
    EXPECT_EQ(flash->violations(), 0u);
  }
}

// The benchmark: German from a pack breaks every word exactly where the compiled-in trie did, through the whole
// Hyphenator pipeline (explicit hyphens, apostrophes, fallback). The other languages likewise.
TEST(HyphenationStore, PackLanguagesHyphenateExactlyAsTheBuiltInTries) {
  SimNorFlash flash(kRegionBytes);
  HyphenationStore store(flash);
  ASSERT_TRUE(store.mount());
  for (const auto& b : kBuiltins)
    ASSERT_EQ(fillFrom(store, packOf(b.code, *b.patterns)), HyphenationStore::Fill::Stored);
  ProviderScope scope(store);

  // Every language's word list, through every language's patterns: 45,000 words through German's alone.
  std::vector<std::string> words;
  for (const auto& b : kBuiltins) {
    if (!b.testWords) continue;
    const auto w = testWords(b.testWords);
    words.insert(words.end(), w.begin(), w.end());
  }
  ASSERT_GT(words.size(), 40000u);
  words.push_back("US-Satellitensystems");
  words.push_back("Donaudampfschifffahrtsgesellschaftskapitän");
  words.push_back("l'état-major");

  for (const auto& b : kBuiltins) {
    SCOPED_TRACE(b.code);
    const LanguageHyphenator reference(*b.patterns, b.cyrillic ? isCyrillicLetter : isLatinLetter,
                                       b.cyrillic ? toLowerCyrillic : toLowerLatin, 2, 2, true,
                                       findLanguageEntry(b.code)->apostropheBreak);
    // One language mapped at a time, as a book open leaves it (kMaxMapped is 2).
    forgetPackPatterns();
    store.unmapAll();
    const LanguageHyphenator* fromPack = Hyphenator::forLanguage(b.code);
    ASSERT_NE(fromPack, nullptr);
    ASSERT_NE(fromPack->patterns().data, b.patterns->data);  // really the mapped copy
    size_t breaks = 0;
    for (const std::string& word : words) {
      for (const bool fallback : {false, true}) {
        Hyphenator::setLanguageHyphenator(&reference);
        const auto expected = Hyphenator::breakOffsets(word, fallback);
        Hyphenator::setLanguageHyphenator(fromPack);
        const auto actual = Hyphenator::breakOffsets(word, fallback);
        ASSERT_EQ(describe(actual), describe(expected)) << word;
        breaks += actual.size();
      }
    }
    EXPECT_GT(breaks, 10000u);
  }
}

TEST(HyphenationStore, NoPackMeansNoPatternsForThatLanguage) {
  SimNorFlash flash(kRegionBytes);
  HyphenationStore store(flash);
  ASSERT_TRUE(store.mount());
  ASSERT_EQ(fillFrom(store, packOf("de", de_patterns)), HyphenationStore::Fill::Stored);
  ProviderScope scope(store);
  EXPECT_NE(Hyphenator::forLanguage("de-DE"), nullptr);
  EXPECT_NE(Hyphenator::forLanguage("ger"), nullptr);
  EXPECT_EQ(Hyphenator::forLanguage("fr"), nullptr);
  EXPECT_NE(Hyphenator::forLanguage("en"), nullptr);  // English stays in the image
}

// forgetPackPatterns() before the store unmaps: a hyphenator a caller still holds finds no breaks rather than
// reading unmapped flash.
TEST(HyphenationStore, AForgottenPackLeavesHeldHyphenatorsHarmless) {
  SimNorFlash flash(kRegionBytes);
  HyphenationStore store(flash);
  ASSERT_TRUE(store.mount());
  ASSERT_EQ(fillFrom(store, packOf("de", de_patterns)), HyphenationStore::Fill::Stored);
  ProviderScope scope(store);
  const LanguageHyphenator* held = Hyphenator::forLanguage("de");
  ASSERT_NE(held, nullptr);
  Hyphenator::setLanguageHyphenator(held);
  EXPECT_FALSE(Hyphenator::breakOffsets("Silbentrennung", false).empty());
  forgetPackPatterns();
  store.unmapAll();
  EXPECT_TRUE(Hyphenator::breakOffsets("Silbentrennung", false).empty());
  // Asked again, the registry maps it again.
  EXPECT_NE(Hyphenator::forLanguage("de"), nullptr);
}

// A section's cache key: the image's own tries of before packs keep the layouts they made; another trie, or none, gets
// a layout of its own.
TEST(HyphenationStore, LayoutKeyKeepsTheImagesLayoutsAndSeparatesOthers) {
  SimNorFlash flash(kRegionBytes);
  HyphenationStore store(flash);
  ASSERT_TRUE(store.mount());
  ASSERT_EQ(fillFrom(store, packOf("de", de_patterns)), HyphenationStore::Fill::Stored);
  ASSERT_EQ(fillFrom(store, packOf("it", pt_patterns)), HyphenationStore::Fill::Stored);  // not Italian's bytes
  ProviderScope scope(store);
  EXPECT_EQ(Hyphenator::layoutKey("de-DE", true), 0u);  // the bytes the image carried
  EXPECT_EQ(Hyphenator::layoutKey("en", true), 0u);
  EXPECT_EQ(Hyphenator::layoutKey("ja", true), 0u);  // not a language the firmware hyphenates: as before
  EXPECT_EQ(Hyphenator::layoutKey("fr", true), kNoPatternsLayoutKey);
  EXPECT_EQ(Hyphenator::layoutKey("it", true),
            esp_rom_crc32_le(0, pt_patterns.data, static_cast<uint32_t>(pt_patterns.size)));
}

namespace {

int gProviderAsks = 0;
bool countingProvider(const char* code, SerializedHyphenationPatterns& out, uint32_t& crc32) {
  ++gProviderAsks;
  return storeProvider(code, out, crc32);
}

}  // namespace

// With hyphenation off a section's key leaves the patterns out, and the provider is not asked for them (on the X3 and
// X4 the ask maps the trie): a pack installed, changed or removed keeps the layouts of a reader who does not
// hyphenate.
TEST(HyphenationStore, LayoutKeyWithHyphenationOffLeavesThePatternsOutUnasked) {
  SimNorFlash flash(kRegionBytes);
  HyphenationStore store(flash);
  ASSERT_TRUE(store.mount());
  ASSERT_EQ(fillFrom(store, packOf("it", pt_patterns)), HyphenationStore::Fill::Stored);  // not Italian's bytes
  ProviderScope scope(store);
  setHyphenationPatternProvider(countingProvider);
  gProviderAsks = 0;
  EXPECT_EQ(Hyphenator::layoutKey("it", false), 0u);
  EXPECT_EQ(Hyphenator::layoutKey("fr", false), 0u);  // no pack: kNoPatternsLayoutKey with hyphenation on
  EXPECT_EQ(0, gProviderAsks);
  EXPECT_EQ(Hyphenator::layoutKey("it", true),
            esp_rom_crc32_le(0, pt_patterns.data, static_cast<uint32_t>(pt_patterns.size)));
  EXPECT_EQ(1, gProviderAsks);
}

// Each language added with packs, from the pack the repo hosts, breaks words exactly as Liang's algorithm over its
// patterns (hyph-utf8's; Hungarian's in assets/hyphenation-patterns/hu/) does (resources/generate_pack_reference.py):
// the hypher trie, the CPHY pack and the firmware's walk all agree with the patterns. The Indic languages break without
// a hyphen.
TEST(HyphenationStore, AddedLanguagesHyphenateAsTheirPatterns) {
  const char* const kAdded[] = {"nl", "cs", "da", "sl", "lt", "ca", "be", "fi", "tr", "hu", "el", "as",
                                "bn", "gu", "hi", "kn", "ml", "mr", "or", "pa", "sa", "ta", "te"};
  SimNorFlash flash(kRegionBytes);
  HyphenationStore store(flash);
  ASSERT_TRUE(store.mount());
  ProviderScope scope(store);
  size_t checked = 0;
  for (const char* code : kAdded) {
    SCOPED_TRACE(code);
    const LanguageEntry* entry = findLanguageEntry(code);
    ASSERT_NE(entry, nullptr);
    ASSERT_EQ(fillFrom(store, hostedPack(code)), HyphenationStore::Fill::Stored);
    forgetPackPatterns();
    store.unmapAll();
    const LanguageHyphenator* hyphenator = Hyphenator::forLanguage(code);
    ASSERT_NE(hyphenator, nullptr);
    EXPECT_EQ(hyphenator->insertsHyphen(), entry->insertsHyphen);
    Hyphenator::setLanguageHyphenator(hyphenator);

    std::ifstream in(std::string(HYPHENATION_PACK_REFERENCE_DIR) + "/" + code + "_reference.txt");
    ASSERT_TRUE(in.good());
    std::string line;
    size_t words = 0;
    size_t breaks = 0;
    while (std::getline(in, line)) {
      if (line.empty() || line[0] == '#') continue;
      const size_t bar = line.find('|');
      ASSERT_NE(bar, std::string::npos) << line;
      const std::string word = line.substr(0, bar);
      const std::vector<CodepointInfo> cps = collectCodepoints(word);
      std::ostringstream expected;
      std::stringstream indexes(line.substr(bar + 1));
      for (std::string index; std::getline(indexes, index, ',');) {
        const size_t i = std::stoul(index);
        ASSERT_LT(i, cps.size()) << word;
        expected << cps[i].byteOffset << (entry->insertsHyphen ? "+ " : " ");
        ++breaks;
      }
      ASSERT_EQ(describe(Hyphenator::breakOffsets(word, false)), expected.str()) << word;
      ++words;
    }
    EXPECT_GE(words, 150u);
    checked += breaks;
  }
  EXPECT_GT(checked, 20000u);
}

namespace {

// `word` with its breaks shown: '-' where the line's end gets a hyphen, '|' where it does not.
std::string broken(const std::string& word) {
  std::string out;
  size_t from = 0;
  for (const auto& b : Hyphenator::breakOffsets(word, false)) {
    out += word.substr(from, b.byteOffset - from) + (b.requiresInsertedHyphen ? "-" : "|");
    from = b.byteOffset;
  }
  return out + word.substr(from);
}

}  // namespace

// A line may end after an apostrophe inside a word, as each language has it: in Ukrainian and Belarusian the sign is
// part of the spelling and the break needs its hyphen, in French an elision is never left at a line's end, and in
// Italian and Turkish it may be, without a hyphen. Short parts stay with their word in all of them.
TEST(HyphenationStore, AnApostropheBreaksAsItsLanguageHasIt) {
  SimNorFlash flash(kRegionBytes);
  HyphenationStore store(flash);
  ASSERT_TRUE(store.mount());
  ProviderScope scope(store);
  const struct {
    const char* language;
    const char* word;
    const char* expected;
  } kCases[] = {
      {"uk", "комп’ютер", "комп’-ютер"},
      {"uk", "комп'ютер", "комп'-ютер"},
      {"uk", "пам’ятати", "пам’-ята-ти"},
      {"uk", "м’ята", "м’ята"},
      {"be", "камп’ютар", "камп’-ютар"},
      {"fr", "aujourd’hui", "au-jourd’hui"},
      {"fr", "lorsqu’ils", "lors-qu’ils"},
      {"fr", "presqu'île", "pres-qu'île"},
      {"fr", "l’homme", "l’homme"},
      {"fr", "presqu’île-là", "pres-qu’île-|là"},
      {"it", "dell’universo", "dell’|uni-ver-so"},
      {"it", "l’uomo", "l’uo-mo"},
      {"tr", "İstanbul’dan", "İs-tan-bul’|dan"},
  };
  const char* stored = "";
  for (const auto& c : kCases) {
    if (std::string(stored) != c.language) {
      ASSERT_EQ(fillFrom(store, hostedPack(c.language)), HyphenationStore::Fill::Stored) << c.language;
      forgetPackPatterns();
      store.unmapAll();
      stored = c.language;
    }
    Hyphenator::setLanguageHyphenator(Hyphenator::forLanguage(c.language));
    EXPECT_EQ(c.expected, broken(c.word)) << c.language;
  }
}

// The middle dot of the geminate l is a letter to the Catalan patterns; words with one came back whole.
TEST(HyphenationStore, CatalanWordsBreakAtTheGeminateL) {
  SimNorFlash flash(kRegionBytes);
  HyphenationStore store(flash);
  ASSERT_TRUE(store.mount());
  ASSERT_EQ(fillFrom(store, hostedPack("ca")), HyphenationStore::Fill::Stored);
  ProviderScope scope(store);
  Hyphenator::setLanguageHyphenator(Hyphenator::forLanguage("ca"));
  EXPECT_EQ(broken("intel·ligent"), "in-tel·-li-gent");
  EXPECT_EQ(broken("pel·lícula"), "pel·-lí-cu-la");
  EXPECT_EQ(broken("col·legi"), "col·-le-gi");
  EXPECT_EQ(broken("IL·LUSIÓ"), "IL·-LU-SIÓ");
  EXPECT_EQ(broken("l’il·lusió"), "l’il·-lu-sió");
  EXPECT_EQ(broken("pellicula·"), "pe-lli-cu-la·") << "a dot at a word's end is a mark beside it";
}

// What Greek needs besides its patterns: both spellings, its capitals, its punctuation and its soft hyphens.
TEST(HyphenationStore, GreekWordsBreakAsTheBookWritesThem) {
  SimNorFlash flash(kRegionBytes);
  HyphenationStore store(flash);
  ASSERT_TRUE(store.mount());
  ASSERT_EQ(fillFrom(store, hostedPack("el")), HyphenationStore::Fill::Stored);
  ProviderScope scope(store);
  for (const char* tag : {"el", "el-GR", "ell", "gre"}) EXPECT_NE(Hyphenator::forLanguage(tag), nullptr) << tag;
  EXPECT_EQ(Hyphenator::forLanguage("grc"), nullptr) << "Ancient Greek has rules of its own";
  Hyphenator::setLanguageHyphenator(Hyphenator::forLanguage("el"));

  EXPECT_EQ(broken("δημοκρατία"), "δη-μο-κρα-τία");
  EXPECT_EQ(broken("ΔΗΜΟΚΡΑΤΊΑ"), "ΔΗ-ΜΟ-ΚΡΑ-ΤΊΑ");
  EXPECT_EQ(broken("όμως"), "όμως") << "no vowel alone at a line's end";
  EXPECT_EQ(broken("ιδέα"), "ιδέα") << "nor at its start";

  // Polytonic: breathings, the grave and the circumflex, the iota subscript.
  EXPECT_EQ(broken("ἄνθρωπος"), "ἄν-θρω-πος");
  EXPECT_EQ(broken("αὐτοκρατορία"), "αὐ-το-κρα-το-ρία") << "a breathing on a diphthong's second vowel";
  EXPECT_EQ(broken("Ῥωμαϊκὴ"), "Ῥω-μαϊ-κὴ");
  EXPECT_EQ(broken("τιμῇς"), "τι-μῇς");

  // The ano teleia as itself and as the middle dot it normalises to, the Greek question mark, guillemets, and an
  // elision's koronis and psili.
  EXPECT_EQ(broken("λόγος\u0387"), "λό-γος\u0387");
  EXPECT_EQ(broken("λόγος\u00B7"), "λό-γος\u00B7");
  EXPECT_EQ(broken("πρόβλημα\u037E"), "πρό-βλη-μα\u037E");
  EXPECT_EQ(broken("«θάλασσα»,"), "«θά-λασ-σα»,");
  EXPECT_EQ(broken("ἀπέναντ\u1FBD"), "ἀπέ-ναντ\u1FBD");
  EXPECT_EQ(broken("ἀπέναντ\u1FBF"), "ἀπέ-ναντ\u1FBF");
  EXPECT_EQ(broken("ἀπέναντ\u2019"), "ἀπέ-ναντ\u2019");

  // A soft hyphen is where its word breaks, and the only place. An apostrophe between two words is one too.
  EXPECT_EQ(broken("δημο\u00ADκρατία"), "δημο\u00AD-κρατία");
  EXPECT_EQ(broken("παρ\u2019όλο"), "παρ\u2019|όλο");

  // Without its pack a soft hyphen still breaks.
  Hyphenator::setLanguageHyphenator(nullptr);
  EXPECT_EQ(broken("δημοκρατία"), "δημοκρατία");
  EXPECT_EQ(broken("δημο\u00ADκρατία"), "δημο\u00AD-κρατία");
}

// A polytonic letter stands for the monotonic one the patterns hold, as Unicode decomposes it
// (resources/generate_pack_reference.py); nothing else in its block is a letter.
TEST(HyphenationStore, PolytonicGreekLettersFoldToMonotonicOnes) {
  std::ifstream in(std::string(HYPHENATION_PACK_REFERENCE_DIR) + "/greek_extended.txt");
  ASSERT_TRUE(in.good());
  std::map<uint32_t, uint32_t> folds;
  for (std::string line; std::getline(in, line);) {
    if (line.empty() || line[0] == '#') continue;
    const size_t bar = line.find('|');
    ASSERT_NE(bar, std::string::npos) << line;
    folds[std::stoul(line.substr(0, bar), nullptr, 16)] = std::stoul(line.substr(bar + 1), nullptr, 16);
  }
  EXPECT_EQ(folds.size(), 218u);
  for (uint32_t cp = 0x1F00; cp <= 0x1FFF; ++cp) {
    const auto fold = folds.find(cp);
    EXPECT_EQ(isGreekLetter(cp), fold != folds.end()) << std::hex << cp;
    if (fold != folds.end()) EXPECT_EQ(toLowerGreek(cp), fold->second) << std::hex << cp;
  }
  // The modern alphabet's own capitals, and what is no letter beside it: the ano teleia, the kai sign, the block's
  // neighbours.
  EXPECT_EQ(toLowerGreek(0x0386), 0x03ACu);  // Ά -> ά
  EXPECT_EQ(toLowerGreek(0x03A3), 0x03C3u);  // Σ -> σ
  EXPECT_EQ(toLowerGreek(0x03CB), 0x03CBu);  // ϋ stays
  for (const uint32_t cp : {0x0387u, 0x03CFu, 0x1EFFu, 0x2000u}) EXPECT_FALSE(isGreekLetter(cp)) << std::hex << cp;
}

// The sets of languages the registry and the packs keep hold each language of the table in a bit of its own.
TEST(HyphenationStore, EachLanguageHasABitOfItsOwn) {
  LanguageBits seen = 0;
  for (const LanguageEntry& entry : getLanguageEntries()) {
    const LanguageBits bit = languageBit(&entry);
    EXPECT_NE(bit, LanguageBits{0}) << entry.cliName;
    EXPECT_EQ(seen & bit, LanguageBits{0}) << entry.cliName;
    seen |= bit;
  }
  EXPECT_EQ(languageBit(nullptr), LanguageBits{0});
}

// Two pack languages are hyphenated at once (the open book's and one more). A third waits for the next book open,
// rather than taking a slot from a language whose hyphenator a caller may hold.
TEST(HyphenationStore, TwoPackLanguagesAtOnceAndAThirdAfterTheNextBookOpen) {
  SimNorFlash flash(kRegionBytes);
  HyphenationStore store(flash);
  ASSERT_TRUE(store.mount());
  for (const char* code : {"it", "pt", "fr"})
    ASSERT_EQ(fillFrom(store, hostedPack(code)), HyphenationStore::Fill::Stored);
  ProviderScope scope(store);
  const LanguageHyphenator* it = Hyphenator::forLanguage("it");
  const LanguageHyphenator* pt = Hyphenator::forLanguage("pt");
  ASSERT_NE(it, nullptr);
  ASSERT_NE(pt, nullptr);
  EXPECT_NE(it, pt);
  EXPECT_EQ(Hyphenator::forLanguage("it-IT"), it);  // asked again, the same slot
  EXPECT_EQ(Hyphenator::forLanguage("fr"), nullptr);
  EXPECT_EQ(it->patterns().size, it_patterns.size);  // still Italian's
  forgetPackPatterns();
  store.unmapAll();
  EXPECT_FALSE(it->hasPatterns());
  const LanguageHyphenator* fr = Hyphenator::forLanguage("fr");
  ASSERT_NE(fr, nullptr);
  EXPECT_EQ(fr->patterns().size, fr_patterns.size);
}
