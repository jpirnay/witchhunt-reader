// A path in the archive may hold a percent sign or a '#' of its own: the folder "50%41 C#" is written "50%2541%20C%23"
// in an address. An address is relative to the folder of the document it stands in, and that folder is a path already.
// The reader joined the two and decoded the whole, so the folder became "50A C#", and the contents list cut it at the
// '#'. Pictures, stylesheets and links went missing, or a link opened another folder's file of the same name.
#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "EpdFontFamily.h"
#include "Epub.h"
#include "Epub/Page.h"
#include "Epub/Section.h"
#include "FsHelpers.h"
#include "GfxRenderer.h"
#include "StoredZipWriter.h"
#include "SyntheticBook.h"

namespace fs = std::filesystem;

namespace {

const std::string kRoot = "50%41 C#/";
const std::string kText = kRoot + "t%42#/";
const std::string kPictures = kRoot + "p%43#/";
const std::string kStyles = kRoot + "s%44#/";
const std::string kLists = kRoot + "n%45#/";

// Spine order. The first item is the wrong one for every link to two.xhtml, which is looked for by its name last.
enum Item { kDecoy, kOne, kTwo, kPicture, kBackground, kTable };

// The address of an archive path, as the rules ask a book to write it.
std::string address(const std::string& path) {
  std::string out;
  for (const char c : path) {
    out += c == '%' ? "%25" : c == '#' ? "%23" : c == ' ' ? "%20" : std::string(1, c);
  }
  return out;
}
// The same from a folder beside its own.
std::string beside(const std::string& path) { return "../" + address(path.substr(kRoot.size())); }

std::string xhtml(const std::string& body) {
  return "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<html xmlns=\"http://www.w3.org/1999/xhtml\" "
         "xmlns:epub=\"http://www.idpf.org/2007/ops\"><head><title>C</title><link rel=\"stylesheet\" "
         "type=\"text/css\" href=\"" +
         beside(kStyles + "main.css") + "\"/></head><body>\n" + body + "\n</body></html>\n";
}

struct BookPaths : testing::Test {
  fs::path work;

  void SetUp() override {
    work = fs::temp_directory_path() / ("book_paths_" + std::to_string(static_cast<long>(getpid())) + "_" +
                                        testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override { fs::remove_all(work); }

  // Contents, printed pages and the cover page in a nav, or in an NCX, a page map and the guide.
  std::shared_ptr<Epub> book(const bool withNav) const {
    test_zip::StoredZipWriter zip;
    zip.add("mimetype", "application/epub+zip");
    zip.add("META-INF/container.xml",
            "<?xml version=\"1.0\"?>\n<container version=\"1.0\" "
            "xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">\n<rootfiles><rootfile full-path=\"" +
                kRoot + "content.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles>\n</container>\n");
    std::string manifest, spine, guide, toc;
    const auto item = [&](const std::string& path, const std::string& type, const std::string& content,
                          const std::string& more = {}) {
      const std::string id = "i" + std::to_string(std::count(manifest.begin(), manifest.end(), '\n'));
      manifest += "<item id=\"" + id + "\" href=\"" + address(path.substr(kRoot.size())) + "\" media-type=\"" + type +
                  "\"" + more + "/>\n";
      zip.add(path, content);
      return id;
    };
    const auto chapter = [&](const std::string& path, const std::string& body) {
      spine += "<itemref idref=\"" + item(path, "application/xhtml+xml", xhtml(body)) + "\"/>";
    };
    const std::string picture = beside(kPictures + "pic.png");
    chapter(kRoot + "a/two.xhtml", "<p id=\"x\">Decoy</p>");
    chapter(kText + "one%46.xhtml", "<p class=\"m\">Marked</p><p><a href=\"two.xhtml#x\">A</a> <a href=\"" +
                                        beside(kText + "two.xhtml") + "#x\">B</a> <a href=\"" +
                                        address("one%46.xhtml") + "\">C</a></p>");
    chapter(kText + "two.xhtml", "<p id=\"x\">Two</p>");
    chapter(kText + "picture.xhtml", "<p>Before</p><p><img src=\"" + picture + "\"/></p>");
    chapter(kText + "background.xhtml", "<div class=\"bg\"><p>Backed</p></div><p>After</p>");
    chapter(kText + "table.xhtml",
            "<table><tr><td>Cell</td><td><img alt=\"\" src=\"" + picture + "\"/></td></tr></table>");
    item(kPictures + "pic.png", "image/png", syntheticPngHeader(200, 240));
    item(kStyles + "main.css", "text/css",
         ".m { font-weight: bold; }\n.bg { background: url(" + beside(kPictures + "back.png") + ") no-repeat; }\n");
    item(kPictures + "back.png", "image/png", syntheticPngHeader(200, 200));
    // Of no chapter: its rule must not reach one.
    item(kStyles + "other.css", "text/css", ".m { font-style: italic; }\n");
    const std::string two = beside(kText + "two.xhtml"), one = beside(kText + "one%46.xhtml");
    if (withNav) {
      item(kLists + "nav.xhtml", "application/xhtml+xml",
           xhtml("<nav epub:type=\"toc\"><ol><li><a href=\"" + one + "\">One</a></li><li><a href=\"" + two +
                 "#x\">Two</a></li></ol></nav><nav epub:type=\"page-list\"><ol><li><a href=\"" + two +
                 "#x\">7</a></li></ol></nav><nav epub:type=\"landmarks\"><ol><li><a epub:type=\"cover\" href=\"" +
                 beside(kText + "picture.xhtml") + "#c\">Cover</a></li></ol></nav>"),
           " properties=\"nav\"");
    } else {
      const std::string ncx =
          item(kLists + "toc.ncx", "application/x-dtbncx+xml",
               "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<ncx xmlns=\"http://www.daisy.org/z3986/2005/ncx/\" "
               "version=\"2005-1\">\n<navMap>\n<navPoint id=\"p1\"><navLabel><text>One</text></navLabel>"
               "<content src=\"" +
                   one + "\"/></navPoint>\n<navPoint id=\"p2\"><navLabel><text>Two</text></navLabel><content src=\"" +
                   two + "#x\"/></navPoint>\n</navMap>\n</ncx>\n");
      item(kLists + "map.xml", "application/oebps-page-map+xml",
           "<?xml version=\"1.0\"?>\n<page-map xmlns=\"http://www.idpf.org/2007/opf\"><page name=\"7\" href=\"" + two +
               "#x\"/></page-map>\n");
      guide = "<guide><reference type=\"cover\" title=\"C\" href=\"" +
              address((kText + "picture.xhtml").substr(kRoot.size())) +
              "#c\"/><reference type=\"text\" title=\"T\" href=\"" +
              address((kText + "two.xhtml").substr(kRoot.size())) + "#x\"/></guide>\n";
      toc = " toc=\"" + ncx + "\"";
    }
    zip.add(kRoot + "content.opf",
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<package xmlns=\"http://www.idpf.org/2007/opf\" "
            "version=\"3.0\" unique-identifier=\"id\">\n<metadata "
            "xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:identifier id=\"id\">book-paths</dc:identifier>"
            "<dc:title>Book Paths</dc:title><dc:language>en</dc:language></metadata>\n<manifest>\n" +
                manifest + "</manifest>\n<spine" + toc + ">" + spine + "</spine>\n" + guide + "</package>\n");
    const std::string path = (work / (withNav ? "nav.epub" : "ncx.epub")).string();
    zip.write(path);
    auto epub = std::make_shared<Epub>(path, (work / "cache").string());
    EXPECT_TRUE(epub->load(true));
    epub->setupCacheDir();
    return epub;
  }

  struct Laid {
    int pictures = 0;                // pages that show one, in a table or not
    std::vector<std::string> links;  // as the reader takes them from the pages
    std::vector<std::pair<std::string, EpdFontFamily::Style>> words;
    std::optional<std::string> printedPage;  // of the first page
  };
  static Laid layOut(const std::shared_ptr<Epub>& epub, const int spine) {
    GfxRenderer renderer;
    Section section(epub, spine, renderer);
    Section::BuildParams params;
    params.viewportWidth = 480;
    params.viewportHeight = 800;
    params.lineCompression = TextScale();
    params.embeddedStyle = true;
    EXPECT_TRUE(section.createSectionFile(params, {}, /*skipEviction=*/true));
    Laid laid;
    for (uint16_t p = 0; p < section.pageCount; ++p) {
      section.currentPage = p;
      const auto page = section.loadPageFromSectionFile();
      if (!page) continue;
      if (page->hasImages()) ++laid.pictures;
      for (const FootnoteEntry& link : page->footnotes) laid.links.emplace_back(link.href);
      for (const auto& el : page->elements) {
        if (el->getTag() != TAG_PageLine) continue;
        const TextBlock& block = *static_cast<const PageLine&>(*el).getBlock();
        for (uint16_t w = 0; w < block.wordCount(); ++w) laid.words.emplace_back(block.wordText(w), block.wordStyle(w));
      }
    }
    laid.printedPage = section.getNearestPrintedPageLabelAtOrBefore(0);
    return laid;
  }
};

TEST_F(BookPaths, AFolderKeepsAPercentSignOfItsOwn) {
  const auto epub = book(/*withNav=*/true);
  ASSERT_EQ(6, epub->getSpineItemsCount());
  EXPECT_EQ(kText + "two.xhtml", epub->getSpineItem(kTwo).href);

  const Laid one = layOut(epub, kOne);
  ASSERT_FALSE(one.words.empty());
  EXPECT_EQ("Marked", one.words[0].first);
  EXPECT_EQ(EpdFontFamily::BOLD, one.words[0].second);  // by its own sheet, and not by the other one
  ASSERT_EQ(3u, one.links.size());
  EXPECT_EQ(kTwo, epub->resolveLinkToSpineIndex(one.links[0], kOne));
  EXPECT_EQ(kTwo, epub->resolveLinkToSpineIndex(one.links[1], kOne));
  EXPECT_EQ(kOne, epub->resolveLinkToSpineIndex(one.links[2], kOne));

  EXPECT_EQ(1, layOut(epub, kPicture).pictures);
  EXPECT_EQ(1, layOut(epub, kBackground).pictures);
  EXPECT_EQ(1, layOut(epub, kTable).pictures);
}

TEST_F(BookPaths, TheBooksListsLeadIntoSuchAFolder) {
  for (const bool withNav : {true, false}) {
    SCOPED_TRACE(withNav ? "nav" : "NCX, page map and guide");
    const auto epub = book(withNav);
    ASSERT_EQ(2, epub->getTocItemsCount());
    EXPECT_EQ(kOne, epub->getTocItem(0).spineIndex);
    EXPECT_EQ(kTwo, epub->getTocItem(1).spineIndex);
    EXPECT_EQ("x", epub->getTocItem(1).anchor);

    const auto printed = epub->findPrintedPageByLabel(7);
    ASSERT_TRUE(printed);
    EXPECT_EQ(kText + "two.xhtml", printed->href);
    EXPECT_EQ("x", printed->anchor);
    EXPECT_EQ(kTwo, epub->getSpineIndexForPath(printed->href));
    EXPECT_EQ(std::optional<std::string>("7"), layOut(epub, kTwo).printedPage);

    EXPECT_EQ(kPictures + "pic.png", epub->getCoverItemHref());
    if (!withNav) {
      EXPECT_EQ(kTwo, epub->getSpineIndexForTextReference());
    }
  }
}

// container.xml gives the package's path as an address (EPUB 3.3, 4.2.6.3.1.3), so a space in it is "%20".
// It was looked for only as written, and such a book did not open. A folder really named "My%20Book" keeps working.
TEST_F(BookPaths, ThePackageIsFoundByAPathInEscapes) {
  struct Case {
    std::vector<std::string> folders;  // in the archive, each with a package of its own
    std::string opened;
  };
  const std::vector<Case> cases = {
      {{"My Book"}, "My Book"},
      {{"My%20Book"}, "My%20Book"},
      {{"My Book", "My%20Book"}, "My%20Book"},  // as written, where that is a file of the book
  };
  for (size_t c = 0; c < cases.size(); ++c) {
    SCOPED_TRACE(c);
    test_zip::StoredZipWriter zip;
    zip.add("mimetype", "application/epub+zip");
    zip.add("META-INF/container.xml",
            "<?xml version=\"1.0\"?>\n<container version=\"1.0\" "
            "xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">\n<rootfiles><rootfile "
            "full-path=\"My%20Book/content.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles>\n"
            "</container>\n");
    for (const std::string& folder : cases[c].folders) {
      zip.add(folder + "/content.opf",
              "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<package xmlns=\"http://www.idpf.org/2007/opf\" "
              "version=\"3.0\" unique-identifier=\"id\">\n<metadata "
              "xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:identifier id=\"id\">p</dc:identifier><dc:title>" +
                  folder +
                  "</dc:title><dc:language>en</dc:language></metadata>\n<manifest><item id=\"one\" href=\"one.xhtml\" "
                  "media-type=\"application/xhtml+xml\"/></manifest>\n<spine><itemref idref=\"one\"/></spine>\n"
                  "</package>\n");
      zip.add(folder + "/one.xhtml", "<html xmlns=\"http://www.w3.org/1999/xhtml\"><body><p>One</p></body></html>\n");
    }
    const std::string path = (work / ("package" + std::to_string(c) + ".epub")).string();
    zip.write(path);

    const auto epub = std::make_shared<Epub>(path, (work / "cache").string());
    EXPECT_TRUE(epub->load(true));
    EXPECT_EQ(cases[c].opened, epub->getTitle());
    if (epub->getSpineItemsCount() != 1) {
      ADD_FAILURE() << "no chapter";
      continue;
    }
    EXPECT_EQ(cases[c].opened + "/one.xhtml", epub->getSpineItem(0).href);
    epub->setupCacheDir();
    EXPECT_EQ("One", layOut(epub, 0).words.at(0).first);

    // Read without opening the book, for the lists.
    PackageMetadata metadata;
    EXPECT_TRUE(Epub(path, (work / "cache").string()).readPackageMetadata(metadata));
    EXPECT_EQ(cases[c].opened, metadata.title);
  }
}

// The document's own folder stays as it is; only the address is decoded.
TEST(BookPathOf, DecodesTheAddressAlone) {
  EXPECT_EQ("a%41/b A.png", FsHelpers::bookPathOf("a%41/", "b%20%41.png"));
  EXPECT_EQ("p%41/b.png", FsHelpers::bookPathOf("a%41/", "../p%2541/b.png"));
  EXPECT_EQ("b.png", FsHelpers::bookPathOf("", "b.png"));
  EXPECT_EQ("a#1/c#.png", FsHelpers::bookPathOf("a#1/", "c%23.png"));

  std::string path, place, scratch;
  FsHelpers::bookPlaceOf("a#%41/", "b%23.xhtml#x%20#y", path, place, scratch);
  EXPECT_EQ("a#%41/b#.xhtml", path);
  EXPECT_EQ("x #y", place);
  FsHelpers::bookPlaceOf("a#%41/", "b.xhtml", path, place, scratch);
  EXPECT_EQ("a#%41/b.xhtml", path);
  EXPECT_EQ("", place);
}

}  // namespace
