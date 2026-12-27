// A book whose files have long names in a script that percent-encoding makes longer: 9 bytes a Chinese character, 6 a
// Cyrillic letter. The parser cut an attribute's value at 383 bytes, so a chapter named with 42 Chinese characters was
// no file of the book and did not open, and a picture showed its replacement text.
#include <gtest/gtest.h>
#include <unistd.h>

#include <filesystem>
#include <memory>
#include <string>

#include "Epub.h"
#include "Epub/Page.h"
#include "Epub/Section.h"
#include "GfxRenderer.h"
#include "SyntheticBook.h"

namespace fs = std::filesystem;

namespace {

// 80 characters, 240 bytes of UTF-8: with the extension just within the 255 bytes a name in a zip may have here.
std::string chineseName(const char* const character, const std::string& extension) {
  std::string name;
  for (int i = 0; i < 80; ++i) name += character;
  return name + extension;
}

std::string percentEncoded(const std::string& name) {
  static const char* const kHex = "0123456789ABCDEF";
  std::string out;
  for (const unsigned char c : name) {
    if (c < 0x80) {
      out.push_back(static_cast<char>(c));
    } else {
      out += {'%', kHex[c >> 4], kHex[c & 15]};
    }
  }
  return out;
}

struct LongNamesTest : testing::Test {
  fs::path work;

  void SetUp() override {
    work = fs::temp_directory_path() / ("long_names_" + std::to_string(::getpid()) + "_" +
                                        testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override {
    std::error_code ec;
    fs::remove_all(work, ec);
  }

  // Two chapters, the second in the file `name`, and a picture `picture` in the book; the contents list names both.
  std::shared_ptr<Epub> book(const std::string& name, const std::string& body, const std::string& picture) const {
    test_zip::StoredZipWriter zip;
    zip.add("mimetype", "application/epub+zip");
    zip.add("META-INF/container.xml",
            "<?xml version=\"1.0\"?>\n<container version=\"1.0\" "
            "xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\"><rootfiles><rootfile full-path=\"content.opf\" "
            "media-type=\"application/oebps-package+xml\"/></rootfiles></container>\n");
    zip.add("content.opf",
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<package xmlns=\"http://www.idpf.org/2007/opf\" "
            "version=\"2.0\" unique-identifier=\"id\"><metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\">"
            "<dc:identifier id=\"id\">long</dc:identifier><dc:title>Long</dc:title><dc:language>en</dc:language>"
            "</metadata><manifest><item id=\"ncx\" href=\"toc.ncx\" media-type=\"application/x-dtbncx+xml\"/>"
            "<item id=\"one\" href=\"one.xhtml\" media-type=\"application/xhtml+xml\"/><item id=\"two\" href=\"" +
                percentEncoded(name) + "\" media-type=\"application/xhtml+xml\"/><item id=\"p\" href=\"" +
                percentEncoded(picture) +
                "\" media-type=\"image/png\"/></manifest><spine toc=\"ncx\"><itemref idref=\"one\"/>"
                "<itemref idref=\"two\"/></spine></package>\n");
    zip.add("toc.ncx",
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<ncx xmlns=\"http://www.daisy.org/z3986/2005/ncx/\" "
            "version=\"2005-1\"><navMap><navPoint id=\"a\"><navLabel><text>One</text></navLabel><content "
            "src=\"one.xhtml\"/></navPoint><navPoint id=\"b\"><navLabel><text>Two</text></navLabel><content src=\"" +
                percentEncoded(name) + "#here\"/></navPoint></navMap></ncx>\n");
    const auto chapter = [](const std::string& content) {
      return "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<html xmlns=\"http://www.w3.org/1999/xhtml\"><head>"
             "<title>C</title></head><body>" +
             content + "</body></html>\n";
    };
    zip.add("one.xhtml", chapter("<p>First.</p>"));
    zip.add(name, chapter(body));
    zip.add(picture, syntheticPngHeader(120, 60));
    const std::string path = (work / "book.epub").string();
    zip.write(path);
    auto epub = std::make_shared<Epub>(path, (work / "cache").string());
    EXPECT_TRUE(epub->load(true));
    epub->setupCacheDir();
    epub->loadImageManifest();
    return epub;
  }

  struct Laid {
    std::string words;
    int images = 0;
  };
  static Laid layOut(const std::shared_ptr<Epub>& epub, const int spine) {
    Section::BuildParams params;
    params.viewportWidth = 480;
    params.viewportHeight = 800;
    params.lineCompression = TextScale();
    GfxRenderer renderer;
    Section section(epub, spine, renderer);
    EXPECT_TRUE(section.createSectionFile(params, {}, /*skipEviction=*/true));
    EXPECT_TRUE(section.loadSectionFile(params));
    Laid out;
    for (section.currentPage = 0; section.currentPage < section.pageCount; ++section.currentPage) {
      const auto page = section.loadPageFromSectionFile();
      if (!page) break;
      for (const auto& el : page->elements) {
        if (el->getTag() == TAG_PageImage) ++out.images;
        if (el->getTag() != TAG_PageLine) continue;
        const TextBlock& block = *static_cast<const PageLine&>(*el).getBlock();
        for (int i = 0; i < block.wordCount(); ++i) out.words += std::string(block.wordText(i)) + " ";
      }
    }
    return out;
  }
};

}  // namespace

TEST_F(LongNamesTest, AChapterWithALongNameOpensAndIsFoundFromTheContents) {
  const std::string name = chineseName("\u7ae0", ".xhtml");
  ASSERT_GT(percentEncoded(name).size(), 700u);
  const auto epub = book(name, "<p id=\"here\">Second.</p>", "p.png");
  ASSERT_EQ(epub->getSpineItemsCount(), 2);
  EXPECT_EQ(epub->getSpineItem(1).href, name);
  EXPECT_EQ(layOut(epub, 1).words, "Second. ");
  ASSERT_EQ(epub->getTocItemsCount(), 2);
  EXPECT_EQ(epub->getSpineIndexForTocIndex(1), 1);
}

TEST_F(LongNamesTest, APictureWithALongNameIsShown) {
  const std::string name = chineseName("\u56fe", ".png");
  const auto laid =
      layOut(book("two.xhtml", "<p>A.</p><img src=\"" + percentEncoded(name) + "\" alt=\"ALT\"/>", name), 1);
  EXPECT_EQ(laid.images, 1);
  EXPECT_EQ(laid.words, "A. ");
}

// Pages saved from the web: the address came after more attributes than the parser kept, and the replacement text too.
TEST_F(LongNamesTest, APictureAfterManyDataAttributesIsShown) {
  std::string img = "<p>A.</p><img";
  for (int i = 0; i < 14; ++i) img += " data-x" + std::to_string(i) + "=\"" + std::to_string(i) + "\"";
  const auto laid = layOut(book("two.xhtml", img + " src=\"p.png\" alt=\"ALT\"/>", "p.png"), 1);
  EXPECT_EQ(laid.images, 1);
  EXPECT_EQ(laid.words, "A. ");
}
