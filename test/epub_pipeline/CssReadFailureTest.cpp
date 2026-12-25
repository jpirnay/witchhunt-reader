// What one failed read costs a book's styles. The rules cache compiled at the first open serves every later one, so a
// stylesheet that a card error kept out of it stayed out until the cache was deleted by hand.
#include <esp_heap_caps.h>
#include <gtest/gtest.h>

#include <filesystem>
#include <memory>
#include <string>

#include "Epub.h"
#include "Epub/Page.h"
#include "Epub/Section.h"
#include "GfxRenderer.h"
#include "HalStorage.h"
#include "StoredZipWriter.h"

namespace fs = std::filesystem;

namespace {

struct CssReadFailureTest : testing::Test {
  fs::path work;
  std::string bookPath;
  uint32_t opfOffset = 0;
  uint32_t cssOffset = 0;

  void SetUp() override {
    work = fs::temp_directory_path() /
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

  void writeBook() {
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
    zip.add("c.xhtml",
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<html xmlns=\"http://www.w3.org/1999/xhtml\"><head>"
            "<title>T</title><link rel=\"stylesheet\" href=\"main.css\" type=\"text/css\"/></head>"
            "<body><p class=\"note\">Some words here.</p></body></html>\n");
    zip.add("main.css", ".note { font-style: italic; }\n");
    bookPath = (work / "book.epub").string();
    zip.write(bookPath);
    opfOffset = zip.payloadOffset("content.opf");
    cssOffset = zip.payloadOffset("main.css");
  }

  std::shared_ptr<Epub> open() const {
    auto epub = std::make_shared<Epub>(bookPath, (work / "cache").string());
    EXPECT_TRUE(epub->load(true));
    return epub;
  }
  static fs::path rulesCache(const Epub& epub) { return fs::path(epub.getCachePath()) / "css_rules.cache"; }

  // Whether the chapter, laid out now, has the stylesheet's italics.
  static bool styled(const std::shared_ptr<Epub>& epub) {
    Section::BuildParams params;
    params.viewportWidth = 480;
    params.viewportHeight = 800;
    params.lineCompression = TextScale();
    params.embeddedStyle = true;
    GfxRenderer renderer;
    Section section(epub, 0, renderer);
    EXPECT_TRUE(section.createSectionFile(params, {}, /*skipEviction=*/true));
    EXPECT_TRUE(section.loadSectionFile(params));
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
