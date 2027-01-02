// The characters the reader's font lacks, drawn in the backup font (BackupFont, discussion #1248), through a whole
// section build: every kind of text a chapter has carries the backup's face at its own size, the section file keeps it,
// and nothing else about the chapter changes (its reading positions, its key without a backup).
#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

#include "Epub.h"
#include "Epub/BlockFontFamilies.h"
#include "Epub/FontSizeLadder.h"
#include "Epub/Page.h"
#include "Epub/Section.h"
#include "Epub/css/CssParser.h"
#include "GfxRenderer.h"
#include "SyntheticBook.h"
#include "test/shims/HostTempDir.h"

namespace fs = std::filesystem;

namespace {

constexpr int kBodyFont = 14;
constexpr int32_t kBackup = 2014;  // the built-in family at 14 pt; its sizes are 2000 + their points
constexpr int32_t kAccent = 0x777;
constexpr int32_t kChosen =
    0x55500 + 29;                     // the chosen family (Backup Font), drawn natively at any size: 14 pt is 29 px
constexpr uint32_t kMissing = 0x416;  // Ж, in every test's text; the body font lacks it, the accent font too
constexpr uint32_t kAlef = 0x5D0;     // the chosen family has it and nothing else outside ASCII

bool lacks(const int fontId, const uint32_t cp) {
  if ((fontId & ~0xFF) == 0x55500) return cp >= 0x80 && cp != kAlef;
  if (fontId == kBodyFont || fontId == kAccent) return cp == kMissing || cp == kAlef;
  return cp == kAlef;
}

struct Word {
  std::string text;
  int32_t fontId;  // 0: the block's
  TextScale scale;
  EpdFontFamily::Style style;
};

struct BackupFontPipeline : testing::Test {
  fs::path work;
  int books = 0;
  BackupFontSet builtIn;    // the built-in font alone, as without the setting
  BackupFontSet chosenToo;  // the chosen family before it

  void SetUp() override {
    work = hostTempDir() /
           (std::string("epub_backup_font_") + testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
    FontSizeLadder sizes;
    for (const uint16_t pt : {12, 14, 16, 18, 20, 22, 24, 26}) sizes.addRung(2000 + pt, pt * 100 / 14);
    builtIn.add(kBackup, sizes);
    FontSizeLadder native;
    native.setNative(0x55500, 29 * 64, 6, 120);
    chosenToo.add(kChosen, native);
    chosenToo.add(kBackup, sizes);
    GfxRenderer::lacks = lacks;
  }
  void TearDown() override {
    GfxRenderer::partialItalic = false;
    GfxRenderer::lacks = nullptr;
    fs::remove_all(work);
  }

  Section::BuildParams params(const bool backup) const {
    Section::BuildParams p;
    p.viewportWidth = 480;
    p.viewportHeight = 800;
    p.lineCompression = TextScale();
    p.fontId = kBodyFont;
    p.embeddedStyle = true;
    if (backup) p.backupFonts = &builtIn;
    return p;
  }

  std::shared_ptr<Epub> book(const std::string& body) { return syntheticBook(work, books++, body); }

  static void take(const TextBlock& block, std::vector<Word>& out) {
    for (uint16_t w = 0; w < block.wordCount(); ++w) {
      const TextBlock::WordFont* font = block.wordFont(w);
      out.push_back({std::string(block.wordText(w)), font ? font->fontId : 0, font ? font->scale : TextScale(),
                     block.wordStyle(w)});
    }
  }

  // Every word of the chapter as it comes back from the section file, tables included.
  std::vector<Word> words(const std::string& body, const Section::BuildParams& p) {
    const auto epub = book(body);
    GfxRenderer renderer;
    Section section(epub, 0, renderer);
    EXPECT_TRUE(section.createSectionFile(p, {}, /*skipEviction=*/true));
    EXPECT_TRUE(section.loadSectionFile(p));
    std::vector<Word> out;
    for (section.currentPage = 0; section.currentPage < section.pageCount; ++section.currentPage) {
      const auto page = section.loadPageFromSectionFile();
      if (!page) {
        ADD_FAILURE() << "page " << section.currentPage;
        break;
      }
      for (const auto& el : page->elements) {
        if (el->getTag() == TAG_PageLine) take(*static_cast<const PageLine&>(*el).getBlock(), out);
        if (el->getTag() == TAG_PageTable) {
          for (const TableRow& row : static_cast<const PageTableFragment&>(*el).getRows()) {
            for (const TableCell& cell : row.cells) {
              for (const auto& line : cell.lines) take(*line, out);
            }
          }
        }
      }
    }
    return out;
  }

  // The words the backup draws, and that nothing else has a missing character.
  static std::vector<Word> backed(const std::vector<Word>& all) {
    std::vector<Word> out;
    for (const Word& word : all) {
      const bool missing = word.text.find("Ж") != std::string::npos;
      EXPECT_EQ(missing, word.fontId >= 2000 && word.fontId < 2100) << word.text << " in " << word.fontId;
      if (missing) out.push_back(word);
    }
    return out;
  }
};

}  // namespace

TEST_F(BackupFontPipeline, OnlyTheMissingCharacterOfAParagraphIsInTheBackup) {
  const auto found = backed(words("<p>One aЖb two.</p>", params(true)));
  ASSERT_EQ(1u, found.size());
  EXPECT_EQ("Ж", found[0].text);
  EXPECT_EQ(kBackup, found[0].fontId);
  EXPECT_EQ(TextScale(), found[0].scale);
}

TEST_F(BackupFontPipeline, WithoutABackupTheTextIsAsBefore) {
  for (const Word& word : words("<p>One aЖb two.</p>", params(false))) EXPECT_EQ(0, word.fontId) << word.text;
}

TEST_F(BackupFontPipeline, AHeadingsCharacterIsAtTheHeadingsSize) {
  // h2 is 1.4 times the body text here: 14 pt's 20 pt face is 142 %, inside the ladder's dead zone.
  const auto found = backed(words("<h2 style=\"font-size: 1.43em\">Ж</h2><p>Ж</p>", params(true)));
  ASSERT_EQ(2u, found.size());
  EXPECT_EQ(2020, found[0].fontId);
  EXPECT_EQ(TextScale(), found[0].scale);
  EXPECT_EQ(kBackup, found[1].fontId);
}

TEST_F(BackupFontPipeline, AParagraphLaidOutInPartsKeepsItToTheEnd) {
  std::string body = "<p>";
  for (int i = 0; i < 300; ++i) body += i % 50 == 49 ? "aЖ " : "word ";
  const auto found = backed(words(body + "</p>", params(true)));
  EXPECT_EQ(6u, found.size());
  for (const Word& word : found) EXPECT_EQ(kBackup, word.fontId);
}

TEST_F(BackupFontPipeline, ATableCellHasItToo) {
  const auto found =
      backed(words("<table><tr><td>aЖb</td><td>two</td></tr><tr><td>three</td><td>Ж</td></tr></table>", params(true)));
  ASSERT_EQ(2u, found.size());
  EXPECT_EQ(kBackup, found[0].fontId);
  EXPECT_EQ(kBackup, found[1].fontId);
}

TEST_F(BackupFontPipeline, AWordInOneOfTheBooksFamiliesFallsBackFromThatFamily) {
  BlockFontFamilies families;
  families.body = CssParser::fontFamilyHash("Book Body") | CssFontFamily::kSerif;
  families.add(CssParser::fontFamilyHash("Display"), kAccent, {});
  Section::BuildParams p = params(true);
  p.fontFamilies = &families;
  const auto all = words("<p>One <span style=\"font-family: Display\">aЖb</span> two.</p>", p);
  const auto found = backed(all);
  ASSERT_EQ(1u, found.size());
  EXPECT_EQ("Ж", found[0].text);
  const auto a = std::find_if(all.begin(), all.end(), [](const Word& w) { return w.text == "a"; });
  ASSERT_NE(all.end(), a);
  EXPECT_EQ(kAccent, a->fontId);
}

TEST_F(BackupFontPipeline, TheReadingPositionsAreThoseOfTheText) {
  // The stub draws every glyph alike in every font, so the pages are the same; what the backup changes is how the words
  // are cut, and the offsets a page starts at must not move with it (KOSync).
  std::string body;
  for (int i = 0; i < 40; ++i) body += "<p>Some words, then наЖиве and Жaba, and some more to fill the lines.</p>";
  std::vector<uint32_t> starts[2];
  for (const bool backup : {false, true}) {
    const auto epub = book(body);
    GfxRenderer renderer;
    Section section(epub, 0, renderer);
    ASSERT_TRUE(section.createSectionFile(params(backup), {}, /*skipEviction=*/true));
    ASSERT_TRUE(section.loadSectionFile(params(backup)));
    for (int page = 0; page < section.pageCount; ++page) {
      starts[backup].push_back(section.getVisibleTextOffsetForPage(static_cast<uint16_t>(page)).value_or(UINT32_MAX));
    }
  }
  EXPECT_GT(starts[0].size(), 1u);
  EXPECT_EQ(starts[0], starts[1]);
}

TEST_F(BackupFontPipeline, TheChosenFamilyDrawsWhatItHasAtTheTextsSize) {
  Section::BuildParams p = params(false);
  p.backupFonts = &chosenToo;
  const auto all = words(
      "<h2 style=\"font-size: 2em\">\u05D0</h2><p>One a\u05D0b and aЖb.</p>"
      "<table><tr><td>\u05D0</td><td>Ж</td></tr></table>",
      p);
  std::vector<int32_t> alef, zhe;
  for (const Word& word : all) {
    if (word.text == "\u05D0") alef.push_back(word.fontId);
    if (word.text == "Ж") zhe.push_back(word.fontId);
  }
  EXPECT_EQ((std::vector<int32_t>{0x55500 + 58, kChosen, kChosen}), alef);
  EXPECT_EQ((std::vector<int32_t>{kBackup, kBackup}), zhe);
}

TEST_F(BackupFontPipeline, ABackupIsAnotherLayoutAndNoneIsTheOneThereWas) {
  const uint32_t none = Section::layoutFingerprintFor(params(false));
  Section::BuildParams p = params(false);
  const BackupFontSet empty;  // a built-in body font: the reader points at its table all the same
  p.backupFonts = &empty;
  EXPECT_EQ(none, Section::layoutFingerprintFor(p));
  EXPECT_NE(none, Section::layoutFingerprintFor(params(true)));
  BackupFontSet other;
  other.add(2016, {});
  p.backupFonts = &other;
  EXPECT_NE(Section::layoutFingerprintFor(params(true)), Section::layoutFingerprintFor(p));
}

TEST_F(BackupFontPipeline, AChosenFamilyIsAnotherLayoutThanWithoutItAndThanAlone) {
  Section::BuildParams p = params(false);
  p.backupFonts = &chosenToo;
  EXPECT_NE(Section::layoutFingerprintFor(params(true)), Section::layoutFingerprintFor(p));
  BackupFontSet alone;
  alone.add(kChosen, {});
  Section::BuildParams q = params(false);
  q.backupFonts = &alone;
  EXPECT_NE(Section::layoutFingerprintFor(q), Section::layoutFingerprintFor(p));
  EXPECT_NE(Section::layoutFingerprintFor(q), Section::layoutFingerprintFor(params(false)));
}

TEST_F(BackupFontPipeline, NativeFallbackSurvivesASectionRoundTrip) {
  GfxRenderer::partialItalic = true;
  auto p = params(true);
  p.backupFonts = &chosenToo;
  p.fontSizeLadder.setNative(0x100, 32 * 64, 10, 120);
  const auto result = words("<p><i>A臺B</i> <b><i>C臺D</i></b></p>", p);
  ASSERT_EQ(6u, result.size());
  const int styles[] = {2, 0, 2, 3, 1, 3};
  for (size_t i = 0; i < result.size(); ++i) {
    EXPECT_EQ(styles[i], result[i].style) << result[i].text;
    EXPECT_EQ(0, result[i].fontId);
  }
}
