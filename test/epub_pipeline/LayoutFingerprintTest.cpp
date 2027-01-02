// Section::layoutFingerprint(): what a section's page numbers are counted in. A starred page keeps it with its page
// number (BookmarkStore), and a page number saved under one fingerprint is only good for a section with the same.
#include <gtest/gtest.h>
#include <unistd.h>

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "Epub.h"
#include "Epub/Section.h"
#include "GfxRenderer.h"

namespace fs = std::filesystem;

namespace {

constexpr int kSpine = 1;
const std::string kFixture = std::string(CORPUS_DIR) + "/test_wrapped_paragraphs.epub";

Section::BuildParams params() {
  Section::BuildParams p;
  p.fontId = 0;
  p.lineCompression = TextScale();
  p.viewportWidth = 480;
  p.viewportHeight = 800;
  return p;
}

struct LayoutFingerprint : testing::Test {
  fs::path work;
  std::shared_ptr<Epub> epub;
  GfxRenderer renderer;

  void SetUp() override {
    work = fs::temp_directory_path() / ("layout_fingerprint_" + std::to_string(::getpid()));
    fs::remove_all(work);
    fs::create_directories(work);
    epub = std::make_shared<Epub>(kFixture, (work / "cache").string());
    ASSERT_TRUE(epub->load(true));
    epub->setupCacheDir();
  }
  void TearDown() override {
    epub.reset();
    fs::remove_all(work);
  }
};

}  // namespace

TEST_F(LayoutFingerprint, ABuildAndALoadOfOneVariantAgreeWithTheParams) {
  Section built(epub, kSpine, renderer);
  EXPECT_EQ(built.layoutFingerprint(), 0u) << "nothing loaded or built yet";
  ASSERT_TRUE(built.createSectionFile(params(), {}, /*skipEviction=*/true));
  EXPECT_NE(built.layoutFingerprint(), 0u);
  EXPECT_EQ(built.layoutFingerprint(), Section::layoutFingerprintFor(params()));

  Section loaded(epub, kSpine, renderer);
  ASSERT_TRUE(loaded.loadSectionFile(params()));
  EXPECT_EQ(loaded.layoutFingerprint(), built.layoutFingerprint());
}

// One input changed in each, from params() with what the input needs to count.
struct Input {
  const char* name;
  std::function<void(Section::BuildParams&)> change;
};

// Every value of BuildParams a layout depends on, one change each. A new one comes here with its field in LayoutKey.
std::vector<Input> inputs() {
  static BlockFontFamilies families;
  static BlockFontFamilies otherFace;
  static BackupFontSet backup;
  static BackupFontSet twoBackups;
  if (families.count == 0) {
    families.add(CssFontFamily::kSerif, 7, FontSizeLadder{});
    otherFace.add(CssFontFamily::kSerif, 8, FontSizeLadder{});
    backup.add(9, FontSizeLadder{});
    twoBackups.add(9, FontSizeLadder{});
    twoBackups.add(10, FontSizeLadder{});
  }
  using P = Section::BuildParams;
  const auto indent = [](const ParagraphIndent value) {
    return [value](P& p) { p.paragraphIndent = static_cast<uint8_t>(value); };
  };
  return {
      {"the params", [](P&) {}},
      {"the font", [](P& p) { p.fontId = 1; }},
      {"the line spacing", [](P& p) { p.lineCompression = TextScale::percent(120); }},
      {"the book's line height", [](P& p) { p.bookLineHeightFloor = TextScale::percent(90); }},
      {"the book's line height and its em",
       [](P& p) {
         p.bookLineHeightFloor = TextScale::percent(90);
         p.lineHeightEmPx = 29;
       }},
      {"the paragraph spacing", [](P& p) { p.extraParagraphSpacing = true; }},
      {"the alignment", [](P& p) { p.paragraphAlignment = 1; }},
      {"no paragraph indent", indent(ParagraphIndent::None)},
      {"half an em of it", indent(ParagraphIndent::HalfEm)},
      {"one em of it", indent(ParagraphIndent::OneEm)},
      {"narrower word gaps", [](P& p) { p.textSpacing = TextSpacing::ofSteps(0, kDefaultLetterSpacingStep); }},
      {"wider word gaps", [](P& p) { p.textSpacing = TextSpacing::ofSteps(8, kDefaultLetterSpacingStep); }},
      {"letters closer together", [](P& p) { p.textSpacing = TextSpacing::ofSteps(kDefaultWordSpacingStep, 4); }},
      {"letters further apart", [](P& p) { p.textSpacing = TextSpacing::ofSteps(kDefaultWordSpacingStep, 6); }},
      {"the width", [](P& p) { p.viewportWidth = 400; }},
      {"the height", [](P& p) { p.viewportHeight = 480; }},
      {"hyphenation", [](P& p) { p.hyphenationEnabled = true; }},
      {"the hyphenation patterns", [](P& p) { p.hyphenationLayoutKey = 1; }},
      {"no widow control", [](P& p) { p.widowOrphanControl = false; }},
      {"page fill", [](P& p) { p.pageFill = true; }},
      {"the font size normalization", [](P& p) { p.fontSizeNormalization = true; }},
      {"the book's style", [](P& p) { p.embeddedStyle = true; }},
      {"the book's body size",
       [](P& p) {
         p.embeddedStyle = p.fontSizeNormalization = true;
         p.bodySizePct = 80;
       }},
      {"the book's families",
       [](P& p) {
         p.embeddedStyle = true;
         p.fontFamilies = &families;
       }},
      {"another face for one of them",
       [](P& p) {
         p.embeddedStyle = true;
         p.fontFamilies = &otherFace;
       }},
      {"Bionic Reading", [](P& p) { p.bionicReadingEnabled = true; }},
      {"the footnote previews", [](P& p) { p.inlineFootnotePreviews = true; }},
      {"the code style", [](P& p) { p.codeStyle = true; }},
      {"the picture rendering", [](P& p) { p.imageRendering = 1; }},
      {"vertical text", [](P& p) { p.verticalText = VerticalText::On; }},
      {"vertical text, automatic", [](P& p) { p.verticalText = VerticalText::Automatic; }},
      {"a backup font", [](P& p) { p.backupFonts = &backup; }},
      {"two of them", [](P& p) { p.backupFonts = &twoBackups; }},
  };
}

Section::BuildParams paramsWith(const Input& input) {
  Section::BuildParams p = params();
  p.fontSizeNormalization = false;
  input.change(p);
  return p;
}

// Two pairs shared a key until version 170, each value hashed as a bare byte: no widow control with no paragraph
// indent, and half an em of indent with vertical text On.
TEST_F(LayoutFingerprint, EveryLayoutInputGivesAnotherFingerprint) {
  std::map<uint32_t, std::string> seen;
  for (const Input& input : inputs()) {
    const auto [at, isNew] = seen.emplace(Section::layoutFingerprintFor(paramsWith(input)), input.name);
    EXPECT_TRUE(isNew) << input.name << " has the fingerprint of " << at->second;
  }
}

// What changes no page leaves the key alone, so that the pages there are stay good.
TEST_F(LayoutFingerprint, AnInputThatChangesNothingIsNotInTheFingerprint) {
  const uint32_t base = Section::layoutFingerprintFor(params());
  BlockFontFamilies families;
  families.add(CssFontFamily::kSerif, 7, FontSizeLadder{});
  Section::BuildParams p = params();
  p.lineHeightEmPx = 29;       // without the book's line height
  p.bodySizePct = 80;          // without the book's style
  p.fontFamilies = &families;  // without the book's style
  p.measureBodySize = true;
  const BackupFontSet noBackup;
  p.backupFonts = &noBackup;
  EXPECT_EQ(Section::layoutFingerprintFor(p), base);
}

// The header holds every input, so a file under the name of another layout is not taken for it.
TEST_F(LayoutFingerprint, AFileMadeForAnotherLayoutIsRefused) {
  const Section::BuildParams asked = paramsWith(inputs().front());
  const auto build = [&](const Section::BuildParams& p) {
    Section section(epub, kSpine, renderer);
    EXPECT_TRUE(section.createSectionFile(p, {}, /*skipEviction=*/true));
  };
  const auto files = [&] {
    std::set<fs::path> found;
    for (const auto& entry : fs::directory_iterator(Epub::spineCacheDir(epub->getCachePath(), kSpine))) {
      const std::string name = entry.path().filename().string();
      if (name.starts_with(std::to_string(kSpine) + "_") && name.ends_with(".bin")) found.insert(entry.path());
    }
    return found;
  };
  for (const Input& input : inputs()) {
    SCOPED_TRACE(input.name);
    epub->removeSpineCaches();
    epub->setupCacheDir();
    build(asked);
    ASSERT_EQ(files().size(), 1u);
    const fs::path name = *files().begin();
    build(paramsWith(input));
    for (const fs::path& other : files()) {
      if (other != name) fs::rename(other, name);
    }
    Section loaded(epub, kSpine, renderer);
    EXPECT_EQ(loaded.loadSectionFile(asked), std::string(input.name) == "the params");
  }
}

// A load that falls back to the no-CSS cache has that variant's pages, not the requested one's.
TEST_F(LayoutFingerprint, TheNoCssFallbackIsTheFallbacksLayout) {
  Section::BuildParams withCss = params();
  withCss.embeddedStyle = true;
  const Section::BuildParams noCss = params();
  {
    Section built(epub, kSpine, renderer);
    ASSERT_TRUE(built.createSectionFile(noCss, {}, /*skipEviction=*/true));
  }
  Section loaded(epub, kSpine, renderer);
  ASSERT_TRUE(loaded.loadSectionFile(withCss));
  ASSERT_TRUE(loaded.isEmbeddedStyleFallback());
  EXPECT_EQ(loaded.layoutFingerprint(), Section::layoutFingerprintFor(noCss));
  EXPECT_NE(loaded.layoutFingerprint(), Section::layoutFingerprintFor(withCss));
}

TEST_F(LayoutFingerprint, ASectionWithoutPagesHasNone) {
  Section section(epub, kSpine, renderer);
  EXPECT_FALSE(section.loadSectionFile(params())) << "nothing built yet";
  EXPECT_EQ(section.layoutFingerprint(), 0u);
  ASSERT_TRUE(section.createSectionFile(params(), {}, /*skipEviction=*/true));
  ASSERT_TRUE(section.clearCache());
  EXPECT_EQ(section.layoutFingerprint(), 0u);
}

// A layout's fingerprint carries the format; formatVersion() names it on its own, for what outlives a layout.
TEST(SectionFormatVersion, IsNeverZero) { EXPECT_NE(Section::formatVersion(), 0u); }
