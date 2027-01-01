// What one failed read costs a book's styles. The rules cache compiled at the first open serves every later one, so a
// stylesheet that a card error kept out of it stayed out until the cache was deleted by hand.
#include <Arduino.h>
#include <BuildArena.h>
#include <esp_heap_caps.h>
#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>

#include "Epub.h"
#include "Epub/Page.h"
#include "Epub/Section.h"
#include "Epub/css/CssParser.h"
#include "GfxRenderer.h"
#include "HalStorage.h"
#include "StoredZipWriter.h"
#include "test/shims/HostTempDir.h"

namespace fs = std::filesystem;

namespace {

struct CssReadFailureTest : testing::Test {
  fs::path work;
  std::string bookPath;
  uint32_t opfOffset = 0;
  uint32_t cssOffset = 0;

  void SetUp() override {
    work = hostTempDir() /
           (std::string("css_read_failure_") + testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
    noFaults();
    writeBook();
  }
  void TearDown() override {
    noFaults();
    std::error_code ec;
    fs::remove_all(work, ec);
  }

  static void noFaults() {
    HalFile::failReadAt = -1;
    HalFile::failReadAtTimes = -1;
  }
  // Fails the read of one entry's first bytes `times` times, or always.
  static void failReads(const uint32_t offset, const int times = -1) {
    HalFile::failReadAt = static_cast<long>(offset);
    HalFile::failReadAtTimes = times;
  }

  // `rules`: how many more the stylesheet has, none of them used. `paragraphs`: how many more the chapter has.
  // `cssBytes`: how long the stylesheet is at least, by a comment at its end.
  void writeBook(const int rules = 0, const int paragraphs = 0, const size_t cssBytes = 0) {
    test_zip::StoredZipWriter zip;
    zip.add("mimetype", "application/epub+zip");
    zip.add("META-INF/container.xml",
            "<?xml version=\"1.0\"?>\n<container version=\"1.0\" "
            "xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\"><rootfiles><rootfile "
            "full-path=\"content.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles></container>\n");
    zip.add("content.opf",
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<package xmlns=\"http://www.idpf.org/2007/opf\" "
            "version=\"3.0\" unique-identifier=\"uid\"><metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\">"
            "<dc:identifier id=\"uid\">read-failure</dc:identifier><dc:title>Styles</dc:title>"
            "<dc:language>en</dc:language></metadata><manifest>"
            "<item id=\"css\" href=\"main.css\" media-type=\"text/css\"/>"
            "<item id=\"gone\" href=\"gone.css\" media-type=\"text/css\"/>"
            "<item id=\"c\" href=\"c.xhtml\" media-type=\"application/xhtml+xml\"/>"
            "</manifest><spine><itemref idref=\"c\"/></spine></package>\n");
    std::string body;
    for (int i = 0; i < paragraphs; ++i) body += "<p class=\"one two\">More words.</p>";
    zip.add("c.xhtml",
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<html xmlns=\"http://www.w3.org/1999/xhtml\"><head>"
            "<title>T</title><link rel=\"stylesheet\" href=\"main.css\" type=\"text/css\"/></head>"
            "<body><p class=\"note\">Some words here.</p>" +
                body + "</body></html>\n");
    std::string css = ".note { font-style: italic; }\n";
    for (int i = 0; i < rules; ++i) css += ".x" + std::to_string(i) + " { font-weight: bold; }\n";
    if (css.size() < cssBytes) css += "/*" + std::string(cssBytes - css.size(), ' ') + "*/\n";
    zip.add("main.css", css);
    bookPath = (work / "book.epub").string();
    zip.write(bookPath);
    opfOffset = zip.payloadOffset("content.opf");
    cssOffset = zip.payloadOffset("main.css");
  }

  // `lent`: the region the load reads the book through, as a first open has the framebuffer.
  std::shared_ptr<Epub> open(BuildArena* const lent = nullptr) const {
    auto epub = std::make_shared<Epub>(bookPath, (work / "cache").string());
    EXPECT_TRUE(epub->load(true, false, lent));
    return epub;
  }
  std::shared_ptr<Epub> openWithFree(const uint32_t heap, BuildArena* const lent = nullptr) const {
    const uint32_t before = ESP.getFreeHeap();
    ESP.setFreeHeap(heap);
    const auto epub = open(lent);
    ESP.setFreeHeap(before);
    return epub;
  }
  static fs::path rulesCache(const Epub& epub) { return fs::path(epub.getCachePath()) / "css_rules.cache"; }

  static Section::BuildParams params() {
    Section::BuildParams params;
    params.viewportWidth = 480;
    params.viewportHeight = 800;
    params.lineCompression = TextScale();
    params.embeddedStyle = true;
    return params;
  }

  // Whether the chapter, laid out now, has the stylesheet's italics. `lent`: the region the build runs in; `degraded`
  // takes whether the chapter's cache says that styles are missing.
  static bool styled(const std::shared_ptr<Epub>& epub, BuildArena* const lent = nullptr, bool* degraded = nullptr) {
    GfxRenderer renderer;
    Section section(epub, 0, renderer);
    section.setExternalBuildScratch(lent);
    EXPECT_TRUE(section.createSectionFile(params(), {}, /*skipEviction=*/true));
    EXPECT_TRUE(section.loadSectionFile(params()));
    if (degraded != nullptr) *degraded = section.isCssLowHeapDegraded();
    const auto page = section.loadPageFromSectionFile();
    if (!page) return false;
    for (const auto& el : page->elements) {
      if (el->getTag() != TAG_PageLine) continue;
      const TextBlock& block = *static_cast<const PageLine&>(*el).getBlock();
      if (block.wordCount() > 0) return (block.wordStyle(0) & EpdFontFamily::ITALIC) != 0;
    }
    return false;
  }
};

}  // namespace

TEST_F(CssReadFailureTest, AStylesheetWhoseReadFailsOnceIsReadAgain) {
  failReads(cssOffset, 1);
  EXPECT_TRUE(styled(open()));
  EXPECT_EQ(HalFile::failReadAt, -1) << "the read never came";
}

// A stylesheet the manifest names and the book does not have, or one damaged in the book, reads the same at every open.
// Left out for good, as it was: compiling again at each open would lay the whole book out again each time.
TEST_F(CssReadFailureTest, AStylesheetThatNeverReadsIsLeftOutForGood) {
  failReads(cssOffset);
  const auto epub = open();
  EXPECT_TRUE(fs::exists(rulesCache(*epub)));
  EXPECT_FALSE(styled(epub));
}

// Without memory for the read's buffers the failure says nothing about the stylesheet: the next open tries again.
TEST_F(CssReadFailureTest, AStylesheetThereWasNoMemoryToReadIsReadAtTheNextOpen) {
  {
    const HostLargestFreeBlock tight(256);
    failReads(cssOffset);
    EXPECT_FALSE(fs::exists(rulesCache(*open())));
  }
  noFaults();
  EXPECT_TRUE(styled(open()));
}

// Read through the lent region it takes no block of the heap, so a small one is not why the read failed. Taken for the
// reason, the one damaged stylesheet kept the rules of all others out of the book, at every open.
TEST_F(CssReadFailureTest, ADamagedStylesheetReadThroughTheLentRegionIsLeftOutForGood) {
  BuildArena lent(48 * 1024);
  ASSERT_TRUE(lent.valid());
  writeBook(0, 0, 100 * 1024);
  failReads(cssOffset);
  const HostLargestFreeBlock noneForARing(30 * 1024);
  EXPECT_TRUE(fs::exists(rulesCache(*open(&lent))));
}

// The rules cache of a book opened before is gone (another firmware's, deleted): the list of stylesheets comes from
// content.opf again, and without it the compile found none and saved an empty cache.
TEST_F(CssReadFailureTest, APackageDocumentWhoseReadFailsOnceIsReadAgain) {
  fs::remove(rulesCache(*open()));
  failReads(opfOffset, 1);
  EXPECT_TRUE(styled(open()));
  EXPECT_EQ(HalFile::failReadAt, -1) << "the read never came";
}

TEST_F(CssReadFailureTest, NoRulesAreSavedWithoutThePackageDocument) {
  fs::remove(rulesCache(*open()));
  failReads(opfOffset);
  EXPECT_FALSE(fs::exists(rulesCache(*open())));
  noFaults();
  EXPECT_TRUE(styled(open()));
}

// The rules cache is whole, and there is no memory to hold its rules when the book is opened. It was taken for a stale
// one: deleted, compiled again, and every chapter with it.
TEST_F(CssReadFailureTest, ARulesCacheThereIsNoMemoryForStays) {
  writeBook(1000);
  const auto epub = open();
  EXPECT_TRUE(styled(epub));
  // Marked, so that a cache written again shows.
  const auto written = fs::last_write_time(rulesCache(*epub)) - std::chrono::hours(1);
  fs::last_write_time(rulesCache(*epub), written);
  {
    const HostLargestFreeBlock tight(4096);
    const auto again = open();
    EXPECT_TRUE(again->getCssParser()->rulesRefused());
    ASSERT_TRUE(fs::exists(rulesCache(*again)));
    EXPECT_EQ(written, fs::last_write_time(rulesCache(*again)));
  }
  GfxRenderer renderer;
  Section section(epub, 0, renderer);
  EXPECT_TRUE(section.loadSectionFile(params())) << "the chapter laid out before is gone";
}

// The same when a chapter is laid out: it has none of its styles, and its cache says so, for the reader to build it
// again. It counted as complete, and stayed plain.
TEST_F(CssReadFailureTest, AChapterLaidOutWithoutRoomForTheRulesIsCachedCssDegraded) {
  writeBook(1400);
  const auto epub = open();
  BuildArena lent(10 * 1024);  // the size of a build's own arena; the rules take 11 KB
  ASSERT_TRUE(lent.valid());
  bool degraded = false;
  EXPECT_FALSE(styled(epub, &lent, &degraded));
  EXPECT_TRUE(degraded);
  EXPECT_TRUE(styled(epub, nullptr, &degraded));
  EXPECT_FALSE(degraded);
}

// Whatever the load failed on: here one read of the card. The cache stays, too: a version byte that did not read was
// taken for another version's, a sheet table that did not for a damaged one.
TEST_F(CssReadFailureTest, AChapterLaidOutWhenTheRulesDidNotReadIsCachedCssDegraded) {
  // The version, the header, and at the file's end the sheet table: its size, its counts and its one sheet.
  const auto size = static_cast<uint32_t>(fs::file_size(rulesCache(*open())));
  for (const uint32_t offset : {0u, 7u, size - 2, size - 12, size - 10}) {
    SCOPED_TRACE(offset);
    const auto epub = open();
    epub->getCssParser()->clearCaches(/*evictEverything=*/true);
    bool degraded = false;
    fs::remove_all(Epub::spineCacheRoot(epub->getCachePath()));  // the chapter with its styles, which would stay
    failReads(offset, 1);
    styled(epub, nullptr, &degraded);
    ASSERT_EQ(HalFile::failReadAt, -1) << "the read never came";
    EXPECT_TRUE(fs::exists(rulesCache(*epub)));
    EXPECT_TRUE(degraded);
    noFaults();
    EXPECT_TRUE(styled(epub, nullptr, &degraded));
    EXPECT_FALSE(degraded);
  }
}

// The rules are loaded, and the card does not give the one the chapter asks for. Taken for a rule the book does not
// have, it stayed out of the chapter for good. A card that fails once costs nothing: the rule is read again at once.
TEST_F(CssReadFailureTest, AChapterLaidOutWithoutARuleTheCardRefusedIsCachedCssDegraded) {
  writeBook(1000);
  const auto epub = open();
  std::ifstream in(rulesCache(*epub), std::ios::binary);
  const std::string cache(std::istreambuf_iterator<char>(in), {});
  const size_t record = cache.find(std::string("\x05\0.note", 7));  // as writeRuleRecord writes it: its length first
  ASSERT_NE(std::string::npos, record);
  for (const int refused : {1, 2}) {
    SCOPED_TRACE(refused);
    bool degraded = false;
    fs::remove_all(Epub::spineCacheRoot(epub->getCachePath()));  // as above
    failReads(static_cast<uint32_t>(record), refused);
    EXPECT_EQ(refused == 1, styled(epub, nullptr, &degraded));
    ASSERT_EQ(HalFile::failReadAt, -1) << "the read never came";
    EXPECT_EQ(refused == 2, degraded);
    noFaults();
    EXPECT_TRUE(styled(epub, nullptr, &degraded));
    EXPECT_FALSE(degraded);
  }
}

// A book whose stylesheets do not compile here (too long for the memory) opens without them, and its chapters are laid
// out once: they are whole as they are, and the next open, which tries again in vain, leaves them alone. It deleted
// them, so every chapter was laid out again after every open. Once the stylesheets do compile they are laid out anew.
TEST_F(CssReadFailureTest, ABookWhoseStylesNeverCompileKeepsItsChapters) {
  const auto openShortOfHeap = [this] { return openWithFree(20 * 1024); };  // Epub::parseCssFiles asks for 24 KB
  {
    const auto epub = openShortOfHeap();
    ASSERT_FALSE(fs::exists(rulesCache(*epub)));
    bool degraded = true;
    EXPECT_FALSE(styled(epub, nullptr, &degraded));
    EXPECT_FALSE(degraded);
    const auto again = openShortOfHeap();
    EXPECT_FALSE(fs::exists(rulesCache(*again)));
    GfxRenderer renderer;
    Section section(again, 0, renderer);
    EXPECT_TRUE(section.loadSectionFile(params())) << "laid out again after every open";
  }
  const auto epub = open();
  ASSERT_TRUE(fs::exists(rulesCache(*epub)));
  GfxRenderer renderer;
  EXPECT_FALSE(Section(epub, 0, renderer).loadSectionFile(params())) << "the plain chapter stayed";
  EXPECT_TRUE(styled(epub));
}

// How long a stylesheet is says nothing about the memory its rules take. It was skipped unless 24 KB and its size were
// free, so on the X3, with 65 KB at a first open, a book with one of 40 KB or more had no styles at any open.
TEST_F(CssReadFailureTest, ALongStylesheetCompilesOnTheHeapOfAnX3) {
  for (const size_t kb : {40u, 72u, 127u}) {
    SCOPED_TRACE(kb);
    writeBook(0, 0, kb * 1024);
    fs::remove_all(work / "cache");
    const auto epub = openWithFree(64900);
    EXPECT_TRUE(fs::exists(rulesCache(*epub)));
    EXPECT_TRUE(styled(epub));
  }
}

// What a long one does take is the inflate ring it is read through, 32 KB at most: from the lent region, or from the
// heap, where it has to leave the 24 KB alone.
TEST_F(CssReadFailureTest, TheInflateRingOfAStylesheetCountsWhereTheHeapHoldsIt) {
  writeBook(0, 0, 100 * 1024);
  EXPECT_FALSE(fs::exists(rulesCache(*openWithFree(55 * 1024))));
  EXPECT_TRUE(fs::exists(rulesCache(*openWithFree(57 * 1024))));

  fs::remove_all(work / "cache");
  BuildArena lent(48 * 1024);
  ASSERT_TRUE(lent.valid());
  EXPECT_FALSE(fs::exists(rulesCache(*openWithFree(23 * 1024, &lent))));
  EXPECT_TRUE(fs::exists(rulesCache(*openWithFree(25 * 1024, &lent))));

  // One too small to read through is as none.
  fs::remove_all(work / "cache");
  BuildArena small(16 * 1024);
  ASSERT_TRUE(small.valid());
  EXPECT_FALSE(fs::exists(rulesCache(*openWithFree(55 * 1024, &small))));

  // A short stylesheet has a short ring, and gone.css, which the book names but does not hold, has none.
  writeBook();
  EXPECT_TRUE(fs::exists(rulesCache(*openWithFree(26 * 1024))));
}

// Without a rules cache nothing is asked of the card for it but once a build. Every element looked for the file again,
// by its tag and twice by each class, and each time the book's folder was searched for it.
TEST_F(CssReadFailureTest, AChapterOfABookWithoutARulesCacheLooksForItOnce) {
  const auto opensOf = [this](const int paragraphs) {
    writeBook(0, paragraphs);
    fs::remove_all(work / "cache");
    const auto epub = open();
    epub->getCssParser()->clear();
    fs::remove(rulesCache(*epub));
    const size_t before = HalFile::opens;
    EXPECT_FALSE(styled(epub));
    return HalFile::opens - before;
  };
  const size_t few = opensOf(1);
  EXPECT_EQ(few, opensOf(200)) << "201 paragraphs, 200 of them with two classes";
}

// Short of heap, the lookups of a chapter are skipped, and it is degraded for it. Not where there is nothing to look
// up: no rules cache, or one without rules, as every text file has.
TEST_F(CssReadFailureTest, SkippedLookupsDegradeOnlyWhereThereAreRules) {
  const auto degradedShortOfHeap = [](const std::shared_ptr<Epub>& epub) {
    const uint32_t free = ESP.getFreeHeap();
    ESP.setFreeHeap(20 * 1024);
    bool degraded = false;
    styled(epub, nullptr, &degraded);
    ESP.setFreeHeap(free);
    return degraded;
  };
  const auto epub = open();
  EXPECT_TRUE(degradedShortOfHeap(epub)) << "the chapter's italics are missing";
  {
    CssParser compiler(epub->getCachePath());
    ASSERT_TRUE(compiler.beginCacheCompile() && compiler.endCacheCompile());
  }
  epub->getCssParser()->clear();
  EXPECT_FALSE(degradedShortOfHeap(epub)) << "a cache without rules";
  epub->getCssParser()->clear();
  fs::remove(rulesCache(*epub));
  EXPECT_FALSE(degradedShortOfHeap(epub)) << "no cache";
}
