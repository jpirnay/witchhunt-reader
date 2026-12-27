// A book whose names have their escapes in the archive too: "das%20Kapitel.xhtml" there and in the book. By the
// standard (EPUB 3.3, 4.2.3) the archive has "das Kapitel.xhtml", which is what the reader looked for alone: the
// chapter could not be laid out, and the contents, the stylesheet, the picture and the font were missing. Such a book
// has to come out as the same book does whose names are right.
#include <gtest/gtest.h>
#include <unistd.h>

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "Epub.h"
#include "Epub/Page.h"
#include "Epub/Section.h"
#include "GfxRenderer.h"
#include "StoredZipWriter.h"
#include "SyntheticBook.h"

namespace fs = std::filesystem;

namespace {

// Every space written as an address has it.
std::string escaped(const std::string& name) {
  std::string out;
  for (const char c : name) out += c == ' ' ? "%20" : std::string(1, c);
  return out;
}

struct EscapedNames : testing::Test {
  fs::path work;

  void SetUp() override {
    work = fs::temp_directory_path() / ("escaped_names_" + std::to_string(static_cast<long>(getpid())) + "_" +
                                        testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override { fs::remove_all(work); }

  // The same book each time. `folder` is that of the package document, in the archive and in container.xml; the other
  // names have their escapes in the archive as well when `inArchive`.
  std::string write(const std::string& file, const std::string& folder, const bool inArchive) const {
    test_zip::StoredZipWriter zip;
    zip.add("mimetype", "application/epub+zip");
    zip.add("META-INF/container.xml",
            "<?xml version=\"1.0\"?>\n<container version=\"1.0\" "
            "xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">\n<rootfiles><rootfile full-path=\"" +
                folder + "content.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles>\n</container>\n");
    std::string manifest;
    const auto item = [&](const std::string& id, const std::string& name, const std::string& type,
                          const std::string& content) {
      manifest += "<item id=\"" + id + "\" href=\"" + escaped(name) + "\" media-type=\"" + type + "\"/>\n";
      zip.add(folder + (inArchive ? escaped(name) : name), content);
    };
    const auto chapter = [&](const std::string& id, const std::string& name, const std::string& body) {
      item(id, name, "application/xhtml+xml",
           "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>C"
           "</title><link rel=\"stylesheet\" type=\"text/css\" href=\"das%20Blatt.css\"/></head><body>\n" +
               body + "\n</body></html>\n");
    };
    chapter("a", "das Kapitel.xhtml",
            "<p class=\"c\">First words</p><p><a href=\"Teil%20zwei/noch eins.xhtml\">Go</a></p>");
    chapter("b", "plain.xhtml",
            "<p>Before</p><p><img alt=\"lost\" src=\"das%20Bild.png\"/></p><p class=\"c\">After</p>");
    item("s", "das Blatt.css", "text/css", ".c { text-align: center; }\n");
    // Linked by no chapter: its rule must reach none.
    item("t", "ein anderes.css", "text/css", ".c { font-weight: bold; }\n");
    item("p", "das Bild.png", "image/png", syntheticPngHeader(200, 240));
    item("f", "die Schrift.ttf", "font/ttf", std::string(100, 'f'));
    item("ncx", "das Verzeichnis.ncx", "application/x-dtbncx+xml",
         "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<ncx xmlns=\"http://www.daisy.org/z3986/2005/ncx/\" "
         "version=\"2005-1\">\n<navMap>\n<navPoint id=\"p1\"><navLabel><text>One</text></navLabel><content "
         "src=\"das%20Kapitel.xhtml\"/></navPoint>\n<navPoint id=\"p2\"><navLabel><text>Two</text></navLabel><content "
         "src=\"plain.xhtml\"/></navPoint>\n</navMap>\n</ncx>\n");
    zip.add(folder + "content.opf",
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<package xmlns=\"http://www.idpf.org/2007/opf\" "
            "version=\"2.0\" unique-identifier=\"id\">\n<metadata "
            "xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:identifier id=\"id\">escaped-names</dc:identifier>"
            "<dc:title>Names</dc:title><dc:language>en</dc:language></metadata>\n<manifest>\n" +
                manifest + "</manifest>\n<spine toc=\"ncx\"><itemref idref=\"a\"/><itemref idref=\"b\"/></spine>\n" +
                "</package>\n");
    const std::string path = (work / file).string();
    zip.write(path);
    return path;
  }

  static std::vector<std::string> laidOut(const std::shared_ptr<Epub>& epub, const int spine) {
    GfxRenderer renderer;
    Section section(epub, spine, renderer);
    Section::BuildParams params;
    params.viewportWidth = 480;
    params.viewportHeight = 800;
    params.lineCompression = TextScale();
    params.embeddedStyle = true;
    if (!section.createSectionFile(params, {}, /*skipEviction=*/true)) return {"not laid out"};
    std::vector<std::string> out;
    for (uint16_t p = 0; p < section.pageCount; ++p) {
      section.currentPage = p;
      const auto page = section.loadPageFromSectionFile();
      if (!page) return {"no page"};
      for (const auto& el : page->elements) {
        std::string line = std::to_string(p) + " " + std::to_string(el->xPos) + "," + std::to_string(el->yPos) + ":";
        if (el->getTag() == TAG_PageLine) {
          const TextBlock& block = *static_cast<const PageLine&>(*el).getBlock();
          for (uint16_t w = 0; w < block.wordCount(); ++w) {
            line += " " + std::to_string(block.wordXpos(w)) + "/" + std::to_string(block.wordStyle(w)) + "/" +
                    std::string(block.wordText(w));
          }
        } else {
          line += " element " + std::to_string(static_cast<int>(el->getTag()));
        }
        out.push_back(line);
      }
    }
    return out;
  }

  // All of a book that depends on its names. `folder`: its package document's.
  std::vector<std::string> described(const std::string& path, const std::string& folder) const {
    const auto epub = std::make_shared<Epub>(path, (work / "cache").string());
    if (!epub->load(true)) return {"not loaded"};
    epub->setupCacheDir();
    std::vector<std::string> out;
    for (int i = 0; i < epub->getTocItemsCount(); ++i) {
      const auto entry = epub->getTocItem(i);
      out.push_back("contents: " + entry.title + " in " + std::to_string(entry.spineIndex));
    }
    for (int i = 0; i < epub->getSpineItemsCount(); ++i) {
      out.push_back("chapter " + std::to_string(i) + ", up to byte " +
                    std::to_string(epub->getCumulativeSpineItemSize(i)));
      for (std::string& line : laidOut(epub, i)) out.push_back(std::move(line));
    }
    out.push_back("stylesheets: " + std::to_string(epub->getCssParser()->sheetRanges().size()));
    size_t size = 0;
    out.push_back(epub->getItemSize(folder + "die Schrift.ttf", &size) ? "font of " + std::to_string(size) : "no font");
    return out;
  }
};

TEST_F(EscapedNames, ABookWithThemInTheArchiveReadsAsTheSameBookWithout) {
  const std::vector<std::string> right = described(write("right.epub", "OEBPS/", false), "OEBPS/");
  ASSERT_GT(right.size(), 10u);
  EXPECT_EQ(right.front(), "contents: One in 0");
  EXPECT_EQ(right[right.size() - 2], "stylesheets: 2");
  EXPECT_EQ(right.back(), "font of 100");
  EXPECT_EQ(described(write("escaped.epub", "OEBPS/", true), "OEBPS/"), right);
  // The folder of the package document too, which is asked for as container.xml has it.
  EXPECT_EQ(described(write("folder.epub", "Mein%20Buch/", true), "Mein%20Buch/"), right);
}

}  // namespace
