// Which TOC a book gets when its EPUB 3 nav and its NCX disagree.
//
// The nav is preferred, and the NCX used to be read only when the nav failed to parse. Converted
// books (Amazon exports among them) pair a nav listing only parts and front matter with an NCX
// carrying every chapter, so they opened with a handful of entries. A parsed nav whose entries map
// to less than half the spine now gives the NCX a chance, and the source with more spine-mapped
// entries wins. The policy cases mirror crosspoint-reader PR #2603 (Ryan Jarvis, @Cabalist).
#include <gtest/gtest.h>

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "Epub.h"
#include "Epub/TocFallbackPolicy.h"
#include "StoredZipWriter.h"
#include "test/shims/HostTempDir.h"

namespace fs = std::filesystem;

namespace {

using toc_fallback::navIsSparse;
using toc_fallback::shouldAdoptNcx;

struct Link {
  std::string href;  // as written in the nav or NCX
  std::string title;
};

// The book's layout: OEBPS/content.opf, chapters under OEBPS/text/, the nav at OEBPS/nav.xhtml and
// the NCX at OEBPS/toc.ncx. Spine files are given relative to OEBPS/; links relative to the
// document that holds them (both sit in OEBPS/).
struct BookShape {
  std::vector<std::string> spine;
  std::vector<Link> nav;
  bool hasNcx = false;
  std::vector<Link> ncx;
  std::vector<Link> navPageList;
  std::vector<Link> ncxPageList;
  bool hasNav = true;  // false: an EPUB 2 book
  std::string navType = "toc";
  std::string navItems;  // the nav's <li>s as written, in the place of `nav`
  std::string navPageListType = "page-list";
};

std::vector<std::string> chapters(const int count) {
  std::vector<std::string> out;
  for (int i = 0; i < count; ++i) out.push_back("text/c" + std::to_string(i) + ".xhtml");
  return out;
}

std::vector<Link> links(const std::vector<int>& chapterIndices, const std::string& titlePrefix,
                        const std::string& dir = "text/") {
  std::vector<Link> out;
  for (const int i : chapterIndices) {
    out.push_back({dir + "c" + std::to_string(i) + ".xhtml", titlePrefix + " " + std::to_string(i)});
  }
  return out;
}

class TocSource : public testing::Test {
 protected:
  fs::path work;
  std::string bookPath;
  std::string cacheDir;

  void SetUp() override {
    work = hostTempDir() / (std::string("toc_source_") + testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
    bookPath = (work / "book.epub").string();
    cacheDir = (work / "cache").string();
  }
  void TearDown() override { fs::remove_all(work); }

  void writeBook(const BookShape& shape) const {
    test_zip::StoredZipWriter zip;
    zip.add("mimetype", "application/epub+zip");
    zip.add("META-INF/container.xml",
            "<?xml version=\"1.0\"?>\n<container version=\"1.0\" "
            "xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">\n<rootfiles><rootfile "
            "full-path=\"OEBPS/content.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles>\n"
            "</container>\n");
    std::string manifest;
    std::string spine;
    for (size_t i = 0; i < shape.spine.size(); ++i) {
      const std::string id = "s" + std::to_string(i);
      manifest += "<item id=\"" + id + "\" href=\"" + shape.spine[i] + "\" media-type=\"application/xhtml+xml\"/>\n";
      spine += "<itemref idref=\"" + id + "\"/>\n";
      zip.add("OEBPS/" + shape.spine[i],
              "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<html xmlns=\"http://www.w3.org/1999/xhtml\">"
              "<head><title>C</title></head><body><p>Spine item " +
                  std::to_string(i) + ".</p></body></html>\n");
    }

    if (shape.hasNav) {
      manifest += "<item id=\"nav\" href=\"nav.xhtml\" properties=\"nav\" media-type=\"application/xhtml+xml\"/>\n";
    }
    std::string navBody = "<nav epub:type=\"" + shape.navType + "\"><ol>\n";
    for (const Link& l : shape.nav) navBody += "<li><a href=\"" + l.href + "\">" + l.title + "</a></li>\n";
    navBody += shape.navItems + "</ol></nav>\n";
    if (!shape.navPageList.empty()) {
      navBody += "<nav epub:type=\"" + shape.navPageListType + "\"><ol>\n";
      for (const Link& l : shape.navPageList) navBody += "<li><a href=\"" + l.href + "\">" + l.title + "</a></li>\n";
      navBody += "</ol></nav>\n";
    }
    if (shape.hasNav) {
      zip.add("OEBPS/nav.xhtml",
              "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<html xmlns=\"http://www.w3.org/1999/xhtml\" "
              "xmlns:epub=\"http://www.idpf.org/2007/ops\"><head><title>Contents</title></head><body>\n" +
                  navBody + "</body></html>\n");
    }

    if (shape.hasNcx) {
      manifest += "<item id=\"ncx\" href=\"toc.ncx\" media-type=\"application/x-dtbncx+xml\"/>\n";
      std::string navPoints;
      for (size_t i = 0; i < shape.ncx.size(); ++i) {
        navPoints += "<navPoint id=\"n" + std::to_string(i) + "\"><navLabel><text>" + shape.ncx[i].title +
                     "</text></navLabel><content src=\"" + shape.ncx[i].href + "\"/></navPoint>\n";
      }
      std::string pageList;
      for (const Link& l : shape.ncxPageList) {
        pageList += "<pageTarget type=\"normal\" value=\"" + l.title + "\"><navLabel><text>" + l.title +
                    "</text></navLabel><content src=\"" + l.href + "\"/></pageTarget>\n";
      }
      if (!pageList.empty()) pageList = "<pageList>\n" + pageList + "</pageList>\n";
      zip.add("OEBPS/toc.ncx",
              "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<ncx xmlns=\"http://www.daisy.org/z3986/2005/ncx/\" "
              "version=\"2005-1\">\n<navMap>\n" +
                  navPoints + "</navMap>\n" + pageList + "</ncx>\n");
    }

    zip.add("OEBPS/content.opf",
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<package xmlns=\"http://www.idpf.org/2007/opf\" "
            "version=\"3.0\" unique-identifier=\"id\">\n<metadata "
            "xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:identifier id=\"id\">toc-source</dc:identifier>"
            "<dc:title>Toc Source</dc:title><dc:language>en</dc:language></metadata>\n<manifest>\n" +
                manifest + "</manifest>\n<spine" + (shape.hasNcx ? " toc=\"ncx\"" : "") + ">\n" + spine +
                "</spine>\n</package>\n");
    fs::remove(bookPath);
    zip.write(bookPath);
  }

  std::unique_ptr<Epub> open() const {
    auto epub = std::make_unique<Epub>(bookPath, cacheDir);
    EXPECT_TRUE(epub->load(true, true));
    return epub;
  }

  static std::vector<std::string> titles(Epub& epub) {
    std::vector<std::string> out;
    for (int i = 0; i < epub.getTocItemsCount(); ++i) out.push_back(epub.getTocItem(i).title);
    return out;
  }
  static std::vector<int> levels(const Epub& epub) {
    std::vector<int> out;
    for (int i = 0; i < epub.getTocItemsCount(); ++i) out.push_back(epub.getTocItem(i).level);
    return out;
  }
  static std::vector<int> spineIndices(const Epub& epub) {
    std::vector<int> out;
    for (int i = 0; i < epub.getTocItemsCount(); ++i) out.push_back(epub.getTocItem(i).spineIndex);
    return out;
  }
};

}  // namespace

// --- The decision table ------------------------------------------------------------------------

TEST(TocFallbackPolicy, AnUnparsedNavIsNeverSparse) {
  EXPECT_FALSE(navIsSparse(false, 0, 20));
  EXPECT_FALSE(navIsSparse(false, 5, 20));
}

TEST(TocFallbackPolicy, ANavMappingUnderHalfTheSpineIsSparse) {
  EXPECT_TRUE(navIsSparse(true, 5, 11));
  EXPECT_TRUE(navIsSparse(true, 0, 8));
  EXPECT_FALSE(navIsSparse(true, 5, 10));
  EXPECT_FALSE(navIsSparse(true, 0, 0));
}

TEST(TocFallbackPolicy, TheNcxMustMapStrictlyMoreToReplaceAParsedNav) {
  EXPECT_TRUE(shouldAdoptNcx(true, 2, true, 12));
  EXPECT_FALSE(shouldAdoptNcx(true, 5, true, 5));
  EXPECT_FALSE(shouldAdoptNcx(true, 5, true, 4));
  EXPECT_FALSE(shouldAdoptNcx(true, 5, true, 0)) << "a stale NCX must not replace a working nav";
  EXPECT_FALSE(shouldAdoptNcx(true, 5, false, 0));
  EXPECT_FALSE(shouldAdoptNcx(true, 0, true, 0));
}

TEST(TocFallbackPolicy, WithoutANavAnyParsedNcxIsTaken) {
  EXPECT_TRUE(shouldAdoptNcx(false, 0, true, 0));
  EXPECT_FALSE(shouldAdoptNcx(false, 0, false, 0));
}

// --- Whole books --------------------------------------------------------------------------------

TEST_F(TocSource, ASparseNavGivesWayToAnNcxListingEveryChapter) {
  BookShape shape;
  shape.spine = chapters(8);
  shape.nav = links({0, 4}, "Part");
  shape.hasNcx = true;
  shape.ncx = links({0, 1, 2, 3, 4, 5, 6, 7}, "Chapter");
  writeBook(shape);

  const auto epub = open();
  ASSERT_EQ(epub->getTocItemsCount(), 8);
  EXPECT_EQ(epub->getTocItem(0).title, "Chapter 0");
  EXPECT_EQ(spineIndices(*epub), (std::vector<int>{0, 1, 2, 3, 4, 5, 6, 7}));
}

TEST_F(TocSource, ASparseNavStaysWhenTheNcxMapsNoMore) {
  BookShape shape;
  shape.spine = chapters(8);
  shape.nav = links({0, 4}, "Nav");
  shape.hasNcx = true;
  shape.ncx = links({0, 4}, "Ncx");
  writeBook(shape);

  const auto epub = open();
  EXPECT_EQ(titles(*epub), (std::vector<std::string>{"Nav 0", "Nav 4"})) << "a tie keeps the nav, entries not doubled";
  EXPECT_EQ(spineIndices(*epub), (std::vector<int>{0, 4}));
}

TEST_F(TocSource, AStaleNcxDoesNotReplaceAWorkingNav) {
  BookShape shape;
  shape.spine = chapters(8);
  shape.nav = links({0, 4}, "Nav");
  shape.hasNcx = true;
  for (int i = 0; i < 8; ++i) {  // files the book does not have: nothing maps
    shape.ncx.push_back({"old/gone" + std::to_string(i) + ".xhtml", "Gone " + std::to_string(i)});
  }
  writeBook(shape);

  const auto epub = open();
  EXPECT_EQ(titles(*epub), (std::vector<std::string>{"Nav 0", "Nav 4"}));
}

TEST_F(TocSource, ANavCoveringHalfTheSpineIsKept) {
  BookShape shape;
  shape.spine = chapters(8);
  shape.nav = links({0, 2, 4, 6}, "Nav");
  shape.hasNcx = true;
  shape.ncx = links({0, 1, 2, 3, 4, 5, 6, 7}, "Ncx");
  writeBook(shape);

  const auto epub = open();
  EXPECT_EQ(epub->getTocItemsCount(), 4);
  EXPECT_EQ(epub->getTocItem(0).title, "Nav 0");
}

TEST_F(TocSource, AnEmptyNavGivesWayToTheNcx) {
  BookShape shape;
  shape.spine = chapters(4);
  shape.hasNcx = true;
  shape.ncx = links({0, 1, 2, 3}, "Ncx");
  writeBook(shape);

  EXPECT_EQ(open()->getTocItemsCount(), 4);
}

// The list ended at the first one, in the nav as in the NCX.
TEST_F(TocSource, AnEntityInATitleDoesNotEndTheList) {
  const std::vector<std::string> expected = {"Caf\xC3\xA9", "Q&A", "\xE2\x80\x9CLast\xE2\x80\x9D"};
  BookShape shape;
  shape.spine = chapters(3);
  const std::vector<Link> written = {
      {"text/c0.xhtml", "Caf&eacute;"}, {"text/c1.xhtml", "Q&A"}, {"text/c2.xhtml", "&ldquo;Last&rdquo;"}};
  shape.nav = written;
  writeBook(shape);
  EXPECT_EQ(titles(*open()), expected);

  shape.nav.clear();
  shape.hasNcx = true;
  shape.ncx = written;
  fs::remove_all(cacheDir);
  writeBook(shape);
  EXPECT_EQ(titles(*open()), expected);
}

TEST_F(TocSource, TheNavsPageListOutlivesAnAdoptedNcx) {
  BookShape shape;
  shape.spine = chapters(8);
  shape.nav = links({0, 4}, "Part");
  shape.navPageList = {{"text/c1.xhtml", "11"}, {"text/c5.xhtml", "12"}};
  shape.hasNcx = true;  // with no <pageList> of its own
  shape.ncx = links({0, 1, 2, 3, 4, 5, 6, 7}, "Chapter");
  writeBook(shape);

  const auto epub = open();
  EXPECT_EQ(epub->getTocItemsCount(), 8);
  const auto page = epub->findPrintedPageByLabel(12);
  ASSERT_TRUE(page.has_value()) << "the nav's printed-page list was dropped by the NCX parse";
  EXPECT_EQ(page->href, "OEBPS/text/c5.xhtml");
}

// Its page list comes after the contents, and was never read: such a book had no "Go to printed page".
TEST_F(TocSource, AnNcxsPageListIsRead) {
  BookShape shape;
  shape.spine = chapters(3);
  shape.hasNav = false;
  shape.hasNcx = true;
  shape.ncx = links({0, 1, 2}, "Chapter");
  shape.ncxPageList = {{"text/c0.xhtml", "iv"}, {"text/c1.xhtml#p11", "11"}, {"text/c2.xhtml#p12", "12"}};
  writeBook(shape);

  const auto epub = open();
  EXPECT_EQ(epub->getTocItemsCount(), 3);
  EXPECT_TRUE(epub->hasNumericPrintedPages());
  const auto page = epub->findPrintedPageByLabel(12);
  ASSERT_TRUE(page.has_value());
  EXPECT_EQ(page->href, "OEBPS/text/c2.xhtml");
  EXPECT_EQ(page->anchor, "p12");
}

TEST_F(TocSource, AnAdoptedNcxBringsItsPageListWhereTheNavHasNone) {
  BookShape shape;
  shape.spine = chapters(8);
  shape.nav = links({0, 4}, "Part");
  shape.hasNcx = true;
  shape.ncx = links({0, 1, 2, 3, 4, 5, 6, 7}, "Chapter");
  shape.ncxPageList = {{"text/c1.xhtml", "11"}, {"text/c5.xhtml", "12"}};
  writeBook(shape);

  const auto epub = open();
  EXPECT_EQ(epub->getTocItemsCount(), 8);
  const auto page = epub->findPrintedPageByLabel(12);
  ASSERT_TRUE(page.has_value());
  EXPECT_EQ(page->href, "OEBPS/text/c5.xhtml");
}

// The nav is parsed a second time then, and has no page list to put in the place of the NCX's.
TEST_F(TocSource, TheNcxsPageListStaysWhereTheNavIsKept) {
  BookShape shape;
  shape.spine = chapters(8);
  shape.nav = links({0, 4}, "Nav");
  shape.hasNcx = true;
  shape.ncx = links({0, 4}, "Ncx");
  shape.ncxPageList = {{"text/c1.xhtml", "11"}, {"text/c5.xhtml", "12"}};
  writeBook(shape);

  const auto epub = open();
  EXPECT_EQ(titles(*epub), (std::vector<std::string>{"Nav 0", "Nav 4"}));
  const auto page = epub->findPrintedPageByLabel(12);
  ASSERT_TRUE(page.has_value());
  EXPECT_EQ(page->href, "OEBPS/text/c5.xhtml");
}

TEST_F(TocSource, TheNavsPageListStaysWhereTheNavIsKept) {
  BookShape shape;
  shape.spine = chapters(8);
  shape.nav = links({0, 4}, "Nav");
  shape.navPageList = {{"text/c1.xhtml", "11"}, {"text/c5.xhtml", "12"}};
  shape.hasNcx = true;
  shape.ncx = links({0, 4}, "Ncx");
  shape.ncxPageList = {{"text/c0.xhtml", "11"}, {"text/c7.xhtml", "12"}};
  writeBook(shape);

  const auto page = open()->findPrintedPageByLabel(12);
  ASSERT_TRUE(page.has_value());
  EXPECT_EQ(page->href, "OEBPS/text/c5.xhtml");
}

// The attribute is a list of words.
TEST_F(TocSource, ANavIsKnownByAWordOfItsType) {
  BookShape shape;
  shape.spine = chapters(2);
  shape.nav = links({0, 1}, "Nav");
  shape.navPageList = {{"text/c1.xhtml", "11"}};
  shape.navType = "frontmatter toc";
  shape.navPageListType = "page-list\nbackmatter";
  writeBook(shape);

  const auto epub = open();
  EXPECT_EQ(titles(*epub), (std::vector<std::string>{"Nav 0", "Nav 1"}));
  const auto page = epub->findPrintedPageByLabel(11);
  ASSERT_TRUE(page.has_value());
  EXPECT_EQ(page->href, "OEBPS/text/c1.xhtml");
}

TEST_F(TocSource, TheNavsPageListIsNotReplacedByTheNcxs) {
  BookShape shape;
  shape.spine = chapters(8);
  shape.nav = links({0, 4}, "Part");
  shape.navPageList = {{"text/c1.xhtml", "11"}, {"text/c5.xhtml", "12"}};
  shape.hasNcx = true;
  shape.ncx = links({0, 1, 2, 3, 4, 5, 6, 7}, "Chapter");
  shape.ncxPageList = {{"text/c0.xhtml", "11"}, {"text/c7.xhtml", "12"}};
  writeBook(shape);

  const auto epub = open();
  EXPECT_EQ(epub->getTocItemsCount(), 8);
  const auto page = epub->findPrintedPageByLabel(12);
  ASSERT_TRUE(page.has_value());
  EXPECT_EQ(page->href, "OEBPS/text/c5.xhtml");
}

// --- Headings without a link --------------------------------------------------------------------
//
// An <li> may name its branch in a <span>. Such a heading was left out, and its chapters looked like those of whatever
// entry came before it.

TEST_F(TocSource, AHeadingWithoutALinkLeadsToItsFirstChapter) {
  BookShape shape;
  shape.spine = chapters(5);
  shape.navItems =
      "<li><a href=\"text/c0.xhtml\">Preface</a></li>"
      "<li><span>Part One</span><ol><li><a href=\"text/c1.xhtml\">One</a></li>"
      "<li><a href=\"text/c2.xhtml\">Two</a></li></ol></li>"
      "<li><span>Part Two</span><ol><li><span>Book One</span><ol><li><a "
      "href=\"text/c3.xhtml#x\">Three</a></li></ol></li>"
      "<li><a href=\"text/c4.xhtml\">Four</a></li></ol></li>";
  writeBook(shape);

  const auto epub = open();
  EXPECT_EQ(titles(*epub),
            (std::vector<std::string>{"Preface", "Part One", "One", "Two", "Part Two", "Book One", "Three", "Four"}));
  EXPECT_EQ(levels(*epub), (std::vector<int>{1, 1, 2, 2, 1, 2, 3, 2}));
  EXPECT_EQ(spineIndices(*epub), (std::vector<int>{0, 1, 1, 2, 3, 3, 3, 4}));
  EXPECT_EQ(epub->getTocItem(4).anchor, "x") << "a heading leads to the same place as the link";
}

// What the chapter list folds by: the same levels, read apart from the entries, in any part of the contents.
TEST_F(TocSource, LevelsAreReadWithoutTheEntries) {
  BookShape shape;
  shape.spine = chapters(3);
  std::vector<int> expected;
  for (int part = 0; part < 60; ++part) {
    const std::string n = std::to_string(part);
    shape.navItems += "<li><a href=\"text/c0.xhtml#p" + n + "\">Part " + n + std::string(part, 'x') + "</a><ol>";
    expected.push_back(1);
    for (int i = 0; i < part % 4 + 1; ++i) {
      shape.navItems += "<li><a href=\"text/c" + std::to_string(i % 3) + ".xhtml#a" + n + "\">Chapter</a></li>";
      expected.push_back(2);
    }
    shape.navItems += "</ol></li>";
  }
  writeBook(shape);

  const auto epub = open();
  const int count = epub->getTocItemsCount();
  ASSERT_EQ(count, static_cast<int>(expected.size()));
  ASSERT_EQ(levels(*epub), expected);
  for (const int first : {0, 1, 17, count - 1}) {
    std::vector<uint8_t> read(count - first);
    ASSERT_TRUE(epub->readTocLevels(first, count - first, read.data()));
    EXPECT_EQ(std::vector<int>(read.begin(), read.end()), std::vector<int>(expected.begin() + first, expected.end()));
  }
  uint8_t level = 0;
  EXPECT_FALSE(epub->readTocLevels(count, 1, &level));
  EXPECT_FALSE(epub->readTocLevels(-1, 1, &level));
}

TEST_F(TocSource, ASpanThatHeadsNoBranchIsNoEntry) {
  BookShape shape;
  shape.spine = chapters(4);
  shape.navItems =
      "<li><span>1</span><a href=\"text/c0.xhtml\">Numbered</a></li>"
      "<li><span><a href=\"text/c1.xhtml\">Wrapped</a></span></li>"
      "<li><a href=\"text/c2.xhtml\">Linked</a><span>p. 7</span><ol><li><a href=\"text/c3.xhtml\">Child</a></li></ol>"
      "<span>after</span><ol><li><a href=\"text/c3.xhtml#b\">Second list</a></li></ol></li>"
      "<li><span>A leaf</span></li>"
      "<li><span>No links</span><ol><li><span>Empty</span></li></ol></li>"
      "<li><span> \n </span><ol><li><a href=\"text/c3.xhtml#c\">Nameless branch</a></li></ol></li>";
  writeBook(shape);

  const auto epub = open();
  EXPECT_EQ(titles(*epub),
            (std::vector<std::string>{"Numbered", "Wrapped", "Linked", "Child", "Second list", "Nameless branch"}));
  EXPECT_EQ(levels(*epub), (std::vector<int>{1, 1, 1, 2, 2, 2}));
}

// --- Nav links relative to another folder -------------------------------------------------------
//
// The nav sits in OEBPS/ but links as if it sat beside the chapters in OEBPS/text/. Each link
// resolves to OEBPS/cN.xhtml, which no spine item matches exactly: the contents list showed every
// title and opened none. Ported from crosspoint-reader PR #2987 (Hoang Manh Linh, @jetaudio).

TEST_F(TocSource, ANavLinkingFromTheWrongFolderStillOpensItsChapters) {
  BookShape shape;
  shape.spine = chapters(8);
  shape.nav = links({0, 1, 2, 3, 4, 5, 6, 7}, "Chapter", /*dir=*/"");
  writeBook(shape);

  const auto epub = open();
  EXPECT_EQ(spineIndices(*epub), (std::vector<int>{0, 1, 2, 3, 4, 5, 6, 7}));
}

TEST_F(TocSource, AFilenameTwoFoldersShareIsNotGuessed) {
  BookShape shape;
  shape.spine = chapters(4);
  shape.spine.push_back("a/notes.xhtml");      // 4
  shape.spine.push_back("extra/notes.xhtml");  // 5
  shape.nav = {{"text/c0.xhtml", "One"}, {"notes.xhtml", "Notes?"}, {"extra/notes.xhtml", "Notes"}};
  writeBook(shape);

  const auto epub = open();
  EXPECT_EQ(spineIndices(*epub), (std::vector<int>{0, -1, 5}));
}

// In-book links resolve through the same filename match, unchanged: the first spine item that
// matches exactly or by filename.
TEST_F(TocSource, InBookLinksStillResolveByFilename) {
  BookShape shape;
  shape.spine = chapters(4);
  shape.nav = links({0, 1, 2, 3}, "Chapter");
  writeBook(shape);

  const auto epub = open();
  EXPECT_EQ(epub->resolveHrefToSpineIndex("c2.xhtml#note"), 2);
  EXPECT_EQ(epub->resolveHrefToSpineIndex("OEBPS/text/c3.xhtml"), 3);
  EXPECT_EQ(epub->resolveHrefToSpineIndex("nowhere.xhtml"), -1);
  EXPECT_EQ(epub->resolveHrefToSpineIndex("#same-file"), -1);
}

// Two spine items with one filename in different folders: a link to the later one by its full path
// opened the earlier one, which matched first by filename. From crosspoint-reader PR #4472 (Justin
// Mitchell).
TEST_F(TocSource, AnExactPathWinsOverAnEarlierItemWithTheSameFilename) {
  BookShape shape;
  shape.spine = chapters(2);
  shape.spine.push_back("text/a/ch01.xhtml");  // 2
  shape.spine.push_back("text/b/ch01.xhtml");  // 3
  shape.nav = links({0, 1}, "Chapter");
  writeBook(shape);

  const auto epub = open();
  EXPECT_EQ(epub->resolveHrefToSpineIndex("OEBPS/text/b/ch01.xhtml#note"), 3);
  EXPECT_EQ(epub->resolveHrefToSpineIndex("OEBPS/text/a/ch01.xhtml"), 2);
  // No item at that path: the first with the filename, as before.
  EXPECT_EQ(epub->resolveHrefToSpineIndex("OEBPS/ch01.xhtml"), 2);
}
