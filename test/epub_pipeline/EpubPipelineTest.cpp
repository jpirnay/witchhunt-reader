// Full-pipeline equivalence tests over the synthetic corpus:
//  1. Warm-cache equivalence — rebuilding over the book-level caches a cold
//     run left behind dumps identically to that run.
//  2. Golden equivalence — two cold builds of every synthetic corpus book dump
//     identically to each other and to the committed golden. Regenerate
//     intentionally changed goldens with: UPDATE_GOLDENS=1 ctest -R EpubPipeline
//
// Every book runs with font-size normalization OFF (the tight ±3% float-rounding
// dead zone). The books whose layout normalization actually changes also run
// with it ON (the ±10% band that snaps publisher near-body
// <span font-size:0.92em> wrappers back to native size), against a golden of
// their own: <book>.golden.txt for OFF, <book>_norm.golden.txt for ON.
//
// The default goldens run with hyphenation and bionic reading off, so they reach one
// line breaker of four. The prose books therefore also run with hyphenation ON
// (<book>_hyph.golden.txt: the two greedy breakers and the page-bottom retry), and
// a few with bionic reading ON (<book>_bionic.golden.txt: the word-list rebuild).
//
// The books set in several font families also run with the families Publisher Fonts lays their blocks out in,
// Accents (<book>_accents.golden.txt). Off and Body Text are the default golden, and All Text is the Accents one:
// Body Text and All Text change only the body font ID, which the shim renderer draws alike.
//
// The books whose text-align matters also run with the book's own alignment (<book>_bookalign.golden.txt): the default
// justifies every block, which hides text-align start and end.
//
// The CJK books also run with vertical text requested: Automatic (<book>_vertical.golden.txt), where each section
// decides from the book, and On (<book>_vertical_on.golden.txt). The default is Off, as for a Latin book.
//
// The shaped books run with their fonts (test/fixtures/fonts) as the shaping face of every font and style, so their
// default goldens hold glyph forms; the Devanagari and Arabic ones also run without a face
// (<book>_unshaped.golden.txt), as in a font that cannot shape them: IndicReorder's forms, and the line pass's code
// points. The Arabic one also runs 1,600 px wide (<book>_1600.golden.txt), where its lines pass the line pass's 128
// slots and take its fallback, and so does the Myanmar one, whose lines end between syllables at both widths.
#include <CacheCipherFile.h>
#include <HalStorage.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>

#include "Epub.h"
#include "Epub/BlockFontFamilies.h"
#include "Epub/css/CssParser.h"
#include "PipelineRunner.h"
#include "test/shims/HostTempDir.h"

namespace fs = std::filesystem;

namespace {

std::string freshCacheDir(const std::string& tag) {
  const auto dir = hostTempDir() / "epub_pipeline_test" / tag;
  fs::remove_all(dir);
  fs::create_directories(dir);
  return dir.string();
}

// The render setting a case turns ON (Unshaped: the book's shaping face OFF; Wide: a 1,600 px viewport); every other
// one stays as in the default.
enum class Variant {
  Default,
  Normalization,
  Hyphenation,
  Bionic,
  Accents,
  BookAlignment,
  Vertical,
  VerticalOn,
  Unshaped,
  Wide,
  ParagraphSpacing
};

// One corpus book under one variant.
struct Case {
  std::string epub;
  Variant variant = Variant::Default;
  // Non-zero: every build is lent a region of this many bytes, as a background build is lent the secondary
  // framebuffer, and lays its lines out in it. The layout must be the heap build's, byte for byte.
  size_t lentArenaBytes = 0;
};

const char* variantName(const Variant v) {
  switch (v) {
    case Variant::Normalization:
      return "fontSizeNormalization";
    case Variant::Hyphenation:
      return "hyphenation";
    case Variant::Bionic:
      return "bionicReading";
    case Variant::Accents:
      return "publisherFontsAccents";
    case Variant::BookAlignment:
      return "booksAlignment";
    case Variant::Vertical:
      return "verticalText";
    case Variant::VerticalOn:
      return "verticalTextOn";
    case Variant::Unshaped:
      return "unshaped";
    case Variant::Wide:
      return "viewport1600";
    case Variant::ParagraphSpacing:
      return "extraParagraphSpacing";
    case Variant::Default:
      break;
  }
  return "default";
}

// Without this gtest dumps the struct as raw bytes in failure messages.
void PrintTo(const Case& c, std::ostream* os) {
  *os << fs::path(c.epub).filename().string() << " [" << variantName(c.variant) << "]";
  if (c.lentArenaBytes != 0) *os << " lent " << c.lentArenaBytes << " B";
}

std::string stem(const std::string& path) { return fs::path(path).stem().string(); }

// The corpus books whose layout normalization changes. For every other book the ON dump is
// byte-identical to OFF, so an ON case would only re-assert the OFF golden under a second name.
const char* const kNormalizationSensitiveBooks[] = {"test_body_size", "test_font_normalization", "test_font_sizes"};

// Books with enough running text that hyphenation splits words, and a hyphenated line lands at
// the bottom of a page (the retry).
const char* const kHyphenationBooks[] = {"test_anchor_pagebreak", "test_inline_images", "test_kerning_ligature",
                                         "test_wrapped_paragraphs"};

// Bionic reading bolds a prefix of every word. Paragraphs over 96 words (test_long_paragraph_spacing
// has seven) are laid out before they end, and the rebuild resumes where it stopped.
const char* const kBionicBooks[] = {"test_long_paragraph_spacing", "test_text_rendering"};

// Books set in several font families (see test/epubs/make_test_font_families.py).
const char* const kFontFamilyBooks[] = {"test_font_families"};

// Books whose text-align matters: the default profile justifies everything, the book's own alignment shows start and
// end resolved along the direction (see test/epubs/make_test_writing_modes.py).
const char* const kBookAlignmentBooks[] = {"test_rtl_markup", "test_bidi_text"};

// Books the reader may set vertically, under Automatic (<book>_vertical.golden.txt): each section decides from its CSS
// writing mode and the book's page progression, and a vertical one is laid out in the turned frame.
const char* const kVerticalBooks[] = {"test_writing_modes", "test_vertical_text", "test_vertical_text_zh_hant",
                                      "test_boxes", "test_inline_images"};

// Books that declare no writing mode, under On (<book>_vertical_on.golden.txt): what an Aozora conversion looks like
// once the reader turns it vertical.
const char* const kVerticalOnBooks[] = {"test_cjk_ja_soseki", "test_cjk_ko_hyeon"};

// The shaped books (see test/epubs/make_test_shaped_indic.py and make_test_shaped_arabic.py) and their fonts, the
// shaping face of every font and style in the default case (see test/fixtures/fonts/README.md).
struct ShapedBook {
  const char* book;
  const char* font;
};
const ShapedBook kShapedBooks[] = {{"test_shaped_arabic", "NotoNaskhArabic-Book-Regular.ttf"},
                                   {"test_shaped_bengali", "NotoSansBengali-Book-Regular.ttf"},
                                   {"test_shaped_bidi_indic", "NotoSansDevanagari-Book-Regular.ttf"},
                                   {"test_shaped_devanagari", "NotoSansDevanagari-Book-Regular.ttf"},
                                   {"test_shaped_malayalam", "NotoSansMalayalam-Book-Regular.ttf"},
                                   {"test_shaped_myanmar", "NotoSansMyanmar-Book-Regular.ttf"},
                                   {"test_shaped_persian", "NotoNaskhArabic-Book-Regular.ttf"},
                                   {"test_shaped_tamil", "NotoSansTamil-Book-Regular.ttf"},
                                   {"test_shaped_urdu", "NotoNaskhArabic-Book-Regular.ttf"}};

// The book's font; null for a book without one.
const char* shapingFontOf(const std::string& book) {
  for (const ShapedBook& shaped : kShapedBooks) {
    if (book == shaped.book) return shaped.font;
  }
  return nullptr;
}

// Shaped books also laid out with no face (<book>_unshaped.golden.txt).
const char* const kUnshapedBooks[] = {"test_shaped_arabic", "test_shaped_devanagari"};

// Books also laid out 1,600 px wide (<book>_1600.golden.txt), with their face: the bidi line pass's fallback, and
// Burmese lines ending between syllables on a line wider than most phrases.
const char* const kWideBooks[] = {"test_shaped_arabic", "test_shaped_myanmar"};

// Books also laid out with Extra Paragraph Spacing on and a fixed 2 em Paragraph Indent (<book>_spacing.golden.txt):
// the reader's paragraphs take both, a degraded table's cells neither, a nested table's cells included.
const char* const kParagraphSpacingBooks[] = {"test_nested_tables"};

// The families as the reader builds them for a 14 pt built-in body (buildBookFontFamilies), with stand-in IDs: the
// built-in sans-serif's rungs are 2000 + their size, the accent families' native sizes 0x12345600, 0x23456700 and
// 0x34567800 | px: the book's three accent families (Stage B phase 3) beside the built-in body. All Text sets them
// beside the book's TTF body, Book Body, in one glyph store; only its body font ID differs, which the shim renderer
// draws alike, so its layout is this one's.
BlockFontFamilies publisherFontFamilies() {
  BlockFontFamilies families;
  families.body = CssParser::fontFamilyHash("Book Body") | CssFontFamily::kSerif;
  FontSizeLadder sans;
  for (const uint16_t pt : {10, 12, 14, 16, 18, 20, 22, 24, 26}) sans.addRung(2000 + pt, pt * 100 / 14);
  families.add(CssFontFamily::kSansSerif, 2014, sans);
  const struct {
    const char* name;
    int32_t base;
    int32_t bodyFontId;
  } accents[] = {
      {"Book Display", 0x12345600, 0x777}, {"Book Script", 0x23456700, 0x888}, {"Book Code", 0x34567800, 0x999}};
  for (const auto& accent : accents) {
    FontSizeLadder native;
    native.setNative(accent.base, (14 * 64 * 150 + 36) / 72, 10, 120);
    families.add(CssParser::fontFamilyHash(accent.name), accent.bodyFontId, native);
  }
  return families;
}
const BlockFontFamilies kAccentsFamilies = publisherFontFamilies();

// Distinguishes the variants' cache dirs and golden files. The default keeps the
// historical unsuffixed golden name so its committed layout stays reviewable
// across the normalization change.
std::string variantSuffix(const Case& c) {
  switch (c.variant) {
    case Variant::Normalization:
      return "_norm";
    case Variant::Hyphenation:
      return "_hyph";
    case Variant::Bionic:
      return "_bionic";
    case Variant::Accents:
      return "_accents";
    case Variant::BookAlignment:
      return "_bookalign";
    case Variant::Vertical:
      return "_vertical";
    case Variant::VerticalOn:
      return "_vertical_on";
    case Variant::Unshaped:
      return "_unshaped";
    case Variant::Wide:
      return "_1600";
    case Variant::ParagraphSpacing:
      return "_spacing";
    case Variant::Default:
      break;
  }
  return "";
}

std::string runOnce(const Case& c, const std::string& cacheDir) {
  pipeline_harness::Profile profile;
  profile.fontSizeNormalization = c.variant == Variant::Normalization;
  profile.hyphenationEnabled = c.variant == Variant::Hyphenation;
  profile.bionicReadingEnabled = c.variant == Variant::Bionic;
  if (c.variant == Variant::Accents) profile.fontFamilies = &kAccentsFamilies;
  if (c.variant == Variant::BookAlignment) profile.paragraphAlignment = static_cast<uint8_t>(CssTextAlign::None);
  if (c.variant == Variant::Vertical) profile.verticalText = VerticalText::Automatic;
  if (c.variant == Variant::VerticalOn) profile.verticalText = VerticalText::On;
  if (c.variant == Variant::Wide) profile.viewportWidth = 1600;
  if (c.variant == Variant::ParagraphSpacing) {
    profile.extraParagraphSpacing = true;
    profile.paragraphIndent = static_cast<uint8_t>(ParagraphIndent::TwoEm);
  }
  if (c.variant != Variant::Unshaped) profile.shapingFontFile = shapingFontOf(stem(c.epub));
  profile.lentArenaBytes = c.lentArenaBytes;
  std::ostringstream dump;
  const bool ok = pipeline_harness::runAndDump(c.epub, cacheDir, profile, dump);
  EXPECT_TRUE(ok) << "pipeline failed for " << c.epub << " (" << variantName(c.variant) << ")\n" << dump.str();
  return dump.str();
}

// Unique per (book, variant, lent size) so no two cases ever share a cache dir.
std::string caseCacheDir(const Case& c, const std::string& tag) {
  const std::string lent = c.lentArenaBytes != 0 ? "_lent" + std::to_string(c.lentArenaBytes) : "";
  return freshCacheDir(stem(c.epub) + variantSuffix(c) + lent + "_" + tag);
}

bool readFile(const fs::path& path, std::string& out) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;
  std::stringstream bytes;
  bytes << in.rdbuf();
  out = bytes.str();
  return true;
}

class EpubPipelineTest : public testing::TestWithParam<Case> {};

// The warm run, over the variants whose layout the book-level cache can change (see warmCases()).
class EpubPipelineWarmTest : public EpubPipelineTest {};

// runAndDump always rebuilds every section, so the second run is not a page cache served without a
// build. What it does read back instead of the archive is the book-level state the first run left:
// book.bin, the compiled CSS index, the image manifest, the banked chapter XHTML and the footnote
// store with its resolved-spine bits.
TEST_P(EpubPipelineWarmTest, RebuildOverWarmBookCacheMatchesColdRun) {
  const Case c = GetParam();
  const std::string cacheDir = caseCacheDir(c, "warm");
  const std::string cold = runOnce(c, cacheDir);
  const std::string warm = runOnce(c, cacheDir);
  EXPECT_EQ(cold, warm) << "rebuilding " << c.epub << " over its warm book cache changed the layout";
}

// Built twice, into separate cache dirs: a nondeterministic build (an uninitialised field, a
// pointer-ordered container) can match the golden once by luck, and must not be allowed to write one.
// A lent-region case is built once and only compared: the golden is the heap build's.
TEST_P(EpubPipelineTest, MatchesGolden) {
  const Case c = GetParam();
  const bool updating = std::getenv("UPDATE_GOLDENS") != nullptr;
  if (updating && c.lentArenaBytes != 0) GTEST_SKIP() << "a lent-region build never writes a golden";
  const std::string dump = runOnce(c, caseCacheDir(c, "a"));
  if (c.lentArenaBytes == 0) {
    ASSERT_EQ(dump, runOnce(c, caseCacheDir(c, "b"))) << "two cold builds of " << c.epub << " diverged";
  }
  const fs::path goldenPath = fs::path(GOLDEN_DIR) / (stem(c.epub) + variantSuffix(c) + ".golden.txt");

  if (updating) {
    std::ofstream(goldenPath, std::ios::binary) << dump;
    GTEST_SKIP() << "golden regenerated: " << goldenPath;
  }
  std::string golden;
  ASSERT_TRUE(readFile(goldenPath, golden))
      << "missing golden " << goldenPath << " — run with UPDATE_GOLDENS=1 to create it";
  EXPECT_EQ(golden, dump) << "layout drift vs golden for " << c.epub << " (" << variantName(c.variant)
                          << ") — if intentional, regenerate with UPDATE_GOLDENS=1 and explain in the commit";

  // A variant is only worth its golden while it still changes this book's layout.
  if (c.variant != Variant::Default) {
    std::string defaultGolden;
    ASSERT_TRUE(readFile(fs::path(GOLDEN_DIR) / (stem(c.epub) + ".golden.txt"), defaultGolden));
    EXPECT_NE(defaultGolden, dump) << c.epub << " no longer lays out differently with " << variantName(c.variant)
                                   << " ON; drop it from its book list and delete its " << variantSuffix(c)
                                   << " golden";
  }
}

template <size_t N>
bool listed(const char* const (&books)[N], const std::string& name) {
  return std::find(std::begin(books), std::end(books), name) != std::end(books);
}

// Every corpus book in the default variant, plus the other variants for the books they cover.
std::vector<Case> corpusCases() {
  std::vector<std::string> paths;
  for (const auto& entry : fs::directory_iterator(CORPUS_DIR)) {
    if (entry.path().extension() == ".epub") paths.push_back(entry.path().string());
  }
  std::sort(paths.begin(), paths.end());

  std::vector<Case> cases;
  for (const auto& path : paths) {
    cases.push_back(Case{path});
    if (listed(kNormalizationSensitiveBooks, stem(path))) cases.push_back(Case{path, Variant::Normalization});
    if (listed(kHyphenationBooks, stem(path))) cases.push_back(Case{path, Variant::Hyphenation});
    if (listed(kBionicBooks, stem(path))) cases.push_back(Case{path, Variant::Bionic});
    if (listed(kFontFamilyBooks, stem(path))) cases.push_back(Case{path, Variant::Accents});
    if (listed(kBookAlignmentBooks, stem(path))) cases.push_back(Case{path, Variant::BookAlignment});
    if (listed(kVerticalBooks, stem(path))) cases.push_back(Case{path, Variant::Vertical});
    if (listed(kVerticalOnBooks, stem(path))) cases.push_back(Case{path, Variant::VerticalOn});
    if (listed(kUnshapedBooks, stem(path))) cases.push_back(Case{path, Variant::Unshaped});
    if (listed(kWideBooks, stem(path))) cases.push_back(Case{path, Variant::Wide});
    if (listed(kParagraphSpacingBooks, stem(path))) cases.push_back(Case{path, Variant::ParagraphSpacing});
  }
  return cases;
}

// Every corpus case again, each build lent a region of the X3's framebuffer size: the lines, their TextBlocks and the
// pages' blocks then live in the region, which this binary fills when a block is rewound (BUILD_ARENA_TRACE), so a
// line used or destroyed after its page went shows here. Compared with the heap build's goldens.
std::vector<Case> lentCases() {
  std::vector<Case> cases = corpusCases();
  for (Case& c : cases) c.lentArenaBytes = 52272;
  return cases;
}

// The X4's 48,000 B, where the line objects' reserve (EpubImageManifest::kWalkArenaReserve) binds: a subset of the
// corpus in its default layout, one or more books for each kind of content the region holds -- images, deferred image
// headers, tables, a table's overflowing cells, nested tables, prose, CJK, bidi, footnotes.
const char* const kX4LentBooks[] = {
    "test_jpeg_images",
    "test_jpeg_metadata_heavy",
    "test_mixed_images",
    "test_inline_images",
    "test_tables",
    "test_table_streaming",
    "test_table_cell_overflow",
    "test_nested_tables",
    "test_wrapped_paragraphs",
    "test_long_paragraph_spacing",
    "test_cjk_ja_soseki",
    "test_cjk_zh_honglou",
    "test_bidi_text",
    "test_inline_footnotes",
    "test_split_footnotes",
};

std::vector<Case> lentX4Cases() {
  std::vector<Case> cases;
  for (Case c : corpusCases()) {
    if (c.variant != Variant::Default || !listed(kX4LentBooks, stem(c.epub))) continue;
    c.lentArenaBytes = 48000;
    cases.push_back(c);
  }
  return cases;
}

// The cases whose warm run can differ from their cold one. What the warm run reads back is the book-level cache,
// which the default layout, normalization (the CSS index's font sizes) and the accent families (its font families)
// all draw on. Hyphenation, bionic reading, an unshaped layout, a wider page and paragraph spacing draw on none of it:
// the language the hyphenator and the shaper need comes from book.bin, which the default warm case of the same book
// already compares (its BOOK line).
std::vector<Case> warmCases() {
  std::vector<Case> cases = corpusCases();
  cases.erase(std::remove_if(cases.begin(), cases.end(),
                             [](const Case& c) {
                               return c.variant == Variant::Hyphenation || c.variant == Variant::Bionic ||
                                      c.variant == Variant::Unshaped || c.variant == Variant::Wide ||
                                      c.variant == Variant::ParagraphSpacing;
                             }),
              cases.end());
  return cases;
}

std::string caseName(const testing::TestParamInfo<Case>& info) {
  std::string name = stem(info.param.epub) + variantSuffix(info.param);
  for (char& c : name)
    if (!isalnum(static_cast<unsigned char>(c))) c = '_';
  return name;
}

INSTANTIATE_TEST_SUITE_P(SyntheticCorpus, EpubPipelineTest, testing::ValuesIn(corpusCases()), caseName);
INSTANTIATE_TEST_SUITE_P(LentRegion, EpubPipelineTest, testing::ValuesIn(lentCases()), caseName);
INSTANTIATE_TEST_SUITE_P(LentRegionX4, EpubPipelineTest, testing::ValuesIn(lentX4Cases()), caseName);
INSTANTIATE_TEST_SUITE_P(SyntheticCorpus, EpubPipelineWarmTest, testing::ValuesIn(warmCases()), caseName);

// A protected book's cache at rest (D2, lib/CacheCipher/CacheCipherFile.h): every book of the corpus laid out in an
// enciphered cache folder gives its golden, cold and then over its warm book cache (which reads book.bin, the CSS
// index, the image manifest and the banked chapters back through the cipher), and leaves no file in the folder that
// is not enciphered on the card. The default layout only: the cipher sits below the layout, which no variant changes.
std::vector<Case> encipheredCases() {
  std::vector<Case> cases = corpusCases();
  cases.erase(std::remove_if(cases.begin(), cases.end(),
                             [](const Case& c) { return c.variant != Variant::Default || c.lentArenaBytes != 0; }),
              cases.end());
  return cases;
}

bool testCacheKey(const uint8_t (&salt)[cache_cipher::kSaltBytes], uint8_t (&key)[cache_cipher::kKeyBytes]) {
  for (size_t i = 0; i < sizeof(key); ++i) key[i] = static_cast<uint8_t>(0xA5 ^ i ^ salt[i % sizeof(salt)]);
  return true;
}

class EpubPipelineEncipheredTest : public EpubPipelineTest {};

TEST_P(EpubPipelineEncipheredTest, EncipheredCacheMatchesGolden) {
  const Case c = GetParam();
  if (std::getenv("UPDATE_GOLDENS") != nullptr) GTEST_SKIP() << "compares with the goldens, never writes one";
  const std::string cacheDir = caseCacheDir(c, "enciphered");
  const std::string folder = Epub::cachePathFor(c.epub, cacheDir);
  fs::create_directories(folder);
  Storage.setCacheKeySource(testCacheKey);
  ASSERT_TRUE(Storage.markCacheFolderEnciphered(folder.c_str()));
  const std::string cold = runOnce(c, cacheDir);
  const std::string warm = runOnce(c, cacheDir);
  Storage.setCacheKeySource(nullptr);

  std::string golden;
  ASSERT_TRUE(readFile(fs::path(GOLDEN_DIR) / (stem(c.epub) + ".golden.txt"), golden));
  EXPECT_EQ(golden, cold) << c.epub << " lays out differently in an enciphered cache folder";
  EXPECT_EQ(golden, warm) << c.epub << " lays out differently over its warm enciphered book cache";

  size_t files = 0;
  for (const auto& entry : fs::recursive_directory_iterator(folder)) {
    if (!entry.is_regular_file() || entry.path().filename() == cache_cipher::kMarkerName) continue;
    std::string bytes;
    ASSERT_TRUE(readFile(entry.path(), bytes));
    if (bytes.empty()) continue;  // an empty file a reader opened and never wrote holds nothing
    ++files;
    EXPECT_EQ(bytes.compare(0, sizeof(cache_cipher::kFileMagic),
                            reinterpret_cast<const char*>(cache_cipher::kFileMagic), sizeof(cache_cipher::kFileMagic)),
              0)
        << entry.path() << " is on the card in the clear";
  }
  EXPECT_GE(files, 3u) << "the build left almost nothing in " << folder;
}

INSTANTIATE_TEST_SUITE_P(SyntheticCorpus, EpubPipelineEncipheredTest, testing::ValuesIn(encipheredCases()), caseName);

// A renamed or dropped corpus book would leave the X4 subset quietly smaller.
TEST(LentRegionX4Subset, EveryListedBookIsInTheCorpus) { EXPECT_EQ(std::size(kX4LentBooks), lentX4Cases().size()); }

}  // namespace
