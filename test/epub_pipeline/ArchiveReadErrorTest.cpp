// A part of the archive's directory that the card does not give: whoever looks an entry up there cannot tell whether
// the book has it. "Not in the book" is kept for good (rules without a stylesheet, a book without its cover, a chapter
// of no size, a picture that is only its text), so the caches must not say it after such an error.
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
#include "GfxRenderer.h"
#include "HalStorage.h"
#include "StoredZipWriter.h"
#include "SyntheticBook.h"
#include "test/shims/HostTempDir.h"

namespace fs = std::filesystem;

namespace {

// The first entries (what every open reads by name) and the last ones are more than one read window (4 KB) of the
// directory away from the ones in the middle, and the directory is behind the end of every cache file.
struct ArchiveReadErrorTest : testing::Test {
  fs::path work;
  std::string bookPath;

  void SetUp() override {
    work = hostTempDir() /
           (std::string("archive_read_error_") + testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
    cardIsWhole();
    writeBook();
  }
  void TearDown() override {
    cardIsWhole();
    std::error_code ec;
    fs::remove_all(work, ec);
  }

  static void cardIsWhole() { HalFile::badFrom = HalFile::badTo = -1; }
  // The card does not read the place where the directory names `entry`.
  void cardLoses(const std::string& entry) const {
    std::ifstream f(bookPath, std::ios::binary);
    const std::string bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    const size_t name = bytes.rfind(entry);
    ASSERT_NE(name, std::string::npos);
    HalFile::badFrom = static_cast<long>(name);
    HalFile::badTo = HalFile::badFrom + 1;
  }

  void writeBook() {
    const auto page = [](const std::string& body) {
      return "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<html xmlns=\"http://www.w3.org/1999/xhtml\"><head>"
             "<title>T</title><link rel=\"stylesheet\" href=\"main.css\" type=\"text/css\"/></head><body>" +
             body + "</body></html>\n";
    };
    test_zip::StoredZipWriter zip;
    zip.add("mimetype", "application/epub+zip");
    zip.add("META-INF/container.xml",
            "<?xml version=\"1.0\"?>\n<container version=\"1.0\" "
            "xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\"><rootfiles><rootfile "
            "full-path=\"content.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles></container>\n");
    zip.add("content.opf",
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<package xmlns=\"http://www.idpf.org/2007/opf\" "
            "version=\"3.0\" unique-identifier=\"uid\"><metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\">"
            "<dc:identifier id=\"uid\">read-error</dc:identifier><dc:title>Errors</dc:title>"
            "<dc:language>en</dc:language></metadata><manifest>"
            "<item id=\"css\" href=\"main.css\" media-type=\"text/css\"/>"
            "<item id=\"cover\" href=\"cover.png\" media-type=\"image/png\" properties=\"cover-image\"/>"
            "<item id=\"pic\" href=\"pic.png\" media-type=\"image/png\"/>"
            "<item id=\"one\" href=\"one.xhtml\" media-type=\"application/xhtml+xml\"/>"
            "<item id=\"two\" href=\"two.xhtml\" media-type=\"application/xhtml+xml\"/>"
            "</manifest><spine><itemref idref=\"one\"/><itemref idref=\"two\"/></spine></package>\n");
    zip.add("one.xhtml", page("<p class=\"note\">Before.</p><p><img src=\"pic.png\" alt=\"pic\"/></p><p>After.</p>"));
    const auto fill = [&zip](const char* const name) {
      for (int i = 100; i < 200; ++i) zip.add(name + std::to_string(i) + ".bin", std::string(1024, 'f'));
    };
    fill("filler/before the ones that matter ");
    zip.add("main.css", ".note { font-style: italic; }\n");
    zip.add("cover.png", syntheticPngHeader(300, 400));
    zip.add("pic.png", syntheticPngHeader(300, 200));
    zip.add("two.xhtml", page("<p>The second chapter.</p>"));
    zip.add("unlisted.css", ".other { font-weight: bold; }\n");
    fill("filler/behind the ones that matter ");
    bookPath = (work / "book.epub").string();
    zip.write(bookPath);
  }

  // As the reader opens a book: the one load that builds again what an earlier one lost.
  std::shared_ptr<Epub> open() const {
    auto epub = std::make_shared<Epub>(bookPath, (work / "cache").string());
    epub->setLostTocRetryEnabled(true);
    EXPECT_TRUE(epub->load(true));
    return epub;
  }
  static bool rulesKept(const Epub& epub) { return fs::exists(fs::path(epub.getCachePath()) / "css_rules.cache"); }
  static bool secondChapterHasASize(const Epub& epub) {
    return epub.getCumulativeSpineItemSize(1) > epub.getCumulativeSpineItemSize(0);
  }

  struct Built {
    bool degraded = false;
    int pictures = 0;
  };
  static Built layOut(const std::shared_ptr<Epub>& epub) {
    Section::BuildParams params;
    params.viewportWidth = 480;
    params.viewportHeight = 800;
    params.lineCompression = TextScale();
    params.embeddedStyle = true;
    epub->loadImageManifest();  // as the reader does before it lays out a chapter
    GfxRenderer renderer;
    Section section(epub, 0, renderer);
    EXPECT_TRUE(section.createSectionFile(params, {}, /*skipEviction=*/true));
    EXPECT_TRUE(section.loadSectionFile(params));
    Built out;
    out.degraded = section.isImageHeaderDegraded();
    for (section.currentPage = 0; section.currentPage < section.pageCount; ++section.currentPage) {
      const auto page = section.loadPageFromSectionFile();
      if (!page) continue;
      for (const auto& el : page->elements) out.pictures += el->getTag() == TAG_PageImage ? 1 : 0;
    }
    return out;
  }
};

}  // namespace

TEST_F(ArchiveReadErrorTest, WithoutOneTheBookIsWhole) {
  const auto epub = open();
  EXPECT_TRUE(rulesKept(*epub));
  EXPECT_EQ(epub->getCoverItemHref(), "cover.png");
  EXPECT_TRUE(secondChapterHasASize(*epub));
  const Built built = layOut(epub);
  EXPECT_FALSE(built.degraded);
  EXPECT_EQ(built.pictures, 1);
}

TEST_F(ArchiveReadErrorTest, AStylesheetTheCardDoesNotNameIsNoMissingOne) {
  for (const char* const sheet : {"main.css", "unlisted.css"}) {
    SCOPED_TRACE(sheet);
    fs::remove_all(work / "cache");
    cardLoses(sheet);
    EXPECT_FALSE(rulesKept(*open()));
    cardIsWhole();
    EXPECT_TRUE(rulesKept(*open()));
  }
}

TEST_F(ArchiveReadErrorTest, TheCoverTheBookNamesIsKept) {
  cardLoses("cover.png");
  EXPECT_EQ(open()->getCoverItemHref(), "cover.png");
  cardIsWhole();
  EXPECT_EQ(open()->getCoverItemHref(), "cover.png");
}

// Nor is it one that is no picture (Epub::usableAsCover()).
TEST_F(ArchiveReadErrorTest, ACoverTheCardDoesNotReadIsKept) {
  cardLoses(syntheticPngHeader(300, 400));
  EXPECT_EQ(open()->getCoverItemHref(), "cover.png");
}

TEST_F(ArchiveReadErrorTest, AChapterWithoutASizeGetsItAtTheNextOpen) {
  cardLoses("two.xhtml");
  EXPECT_FALSE(secondChapterHasASize(*open()));
  EXPECT_TRUE(Epub(bookPath, (work / "cache").string()).needsFirstOpenIndexing());
  cardIsWhole();
  const auto epub = open();
  EXPECT_TRUE(secondChapterHasASize(*epub));
  EXPECT_FALSE(fs::exists(fs::path(epub->getCachePath()) / "toc.retry"));
}

// A place that never reads again costs three builds, not one at every open.
TEST_F(ArchiveReadErrorTest, ACardThatNeverGivesItStopsCostingABuild) {
  cardLoses("two.xhtml");
  for (int i = 0; i < 3; ++i) open();
  const fs::path index = fs::path(open()->getCachePath()) / "book.bin";
  fs::last_write_time(index, fs::file_time_type::clock::now() - std::chrono::hours(24));
  const auto before = fs::last_write_time(index);
  const auto epub = open();
  EXPECT_EQ(fs::last_write_time(index), before) << "built once more";
  EXPECT_EQ(epub->getSpineItemsCount(), 2);
}

// The chapter's cache says that pictures are missing, as after a heap too small for them: the reader lays it out again.
TEST_F(ArchiveReadErrorTest, APictureTheCardDoesNotNameIsNotItsTextForGood) {
  const auto epub = open();
  cardLoses("pic.png");
  const Built without = layOut(epub);
  EXPECT_EQ(without.pictures, 0);
  EXPECT_TRUE(without.degraded);
  cardIsWhole();
  const Built whole = layOut(open());
  EXPECT_EQ(whole.pictures, 1);
  EXPECT_FALSE(whole.degraded);
}
