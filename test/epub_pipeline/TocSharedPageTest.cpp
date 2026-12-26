// Previous and Next Section where TOC entries of one spine item start on the same page.
//
// An anchored entry gets a page of its own (ChapterHtmlSlimParser::breakPageBeforeTocAnchor), but not on a later row of
// a table, and entries that name one file without an anchor all start at its page 0. A step from the page's entry to
// the one beside it in the TOC may then stay on the page: the button did nothing, at every press. Every book here goes
// through the real build; the steps are the reader's (EpubReaderActivity, BTN_PREV_SECTION and BTN_NEXT_SECTION), which
// asks the Section for the entry of the page shown, then for the one before or after it.
#include <Arduino.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

#include "Epub.h"
#include "Epub/Section.h"
#include "GfxRenderer.h"
#include "StoredZipWriter.h"

namespace fs = std::filesystem;

namespace {

Section::BuildParams params() {
  Section::BuildParams p;
  p.fontId = 0;
  p.lineCompression = TextScale();
  p.viewportWidth = 480;
  p.viewportHeight = 800;
  p.fontSizeNormalization = false;
  p.embeddedStyle = false;
  return p;
}

// A book of one file per entry of `bodies` (c0.xhtml, c1.xhtml, ...), its NCX naming `tocTargets` in their order.
std::shared_ptr<Epub> writeBook(const fs::path& work, const std::vector<std::string>& bodies,
                                const std::vector<std::string>& tocTargets) {
  test_zip::StoredZipWriter zip;
  zip.add("mimetype", "application/epub+zip");
  zip.add("META-INF/container.xml",
          "<?xml version=\"1.0\"?>\n<container version=\"1.0\" "
          "xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">\n<rootfiles><rootfile "
          "full-path=\"content.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles>\n</container>\n");
  std::string manifest = "<item id=\"ncx\" href=\"toc.ncx\" media-type=\"application/x-dtbncx+xml\"/>\n";
  std::string spine;
  for (size_t i = 0; i < bodies.size(); ++i) {
    const std::string id = "c" + std::to_string(i);
    manifest += "<item id=\"" + id + "\" href=\"" + id + ".xhtml\" media-type=\"application/xhtml+xml\"/>\n";
    spine += "<itemref idref=\"" + id + "\"/>\n";
    zip.add(id + ".xhtml",
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<html xmlns=\"http://www.w3.org/1999/xhtml\">"
            "<head><title>C</title></head><body>" +
                bodies[i] + "</body></html>\n");
  }
  std::string points;
  for (size_t i = 0; i < tocTargets.size(); ++i) {
    points += "<navPoint id=\"n" + std::to_string(i) + "\"><navLabel><text>Entry " + std::to_string(i) +
              "</text></navLabel><content src=\"" + tocTargets[i] + "\"/></navPoint>\n";
  }
  zip.add("toc.ncx",
          "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<ncx xmlns=\"http://www.daisy.org/z3986/2005/ncx/\" "
          "version=\"2005-1\">\n<navMap>\n" +
              points + "</navMap>\n</ncx>\n");
  zip.add("content.opf",
          "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<package xmlns=\"http://www.idpf.org/2007/opf\" "
          "version=\"3.0\" unique-identifier=\"id\">\n<metadata "
          "xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:identifier id=\"id\">toc-shared</dc:identifier>"
          "<dc:title>Toc Shared</dc:title><dc:language>en</dc:language></metadata>\n<manifest>\n" +
              manifest + "</manifest>\n<spine toc=\"ncx\">\n" + spine + "</spine>\n</package>\n");
  const std::string path = (work / "book.epub").string();
  zip.write(path);
  auto epub = std::make_shared<Epub>(path, (work / "cache").string());
  EXPECT_TRUE(epub->load(true));
  epub->setupCacheDir();
  return epub;
}

std::string rowId(const int row) {
  char buf[8];
  snprintf(buf, sizeof(buf), "r%02d", row);
  return buf;
}

class TocSharedPage : public testing::Test {
 protected:
  fs::path work;
  GfxRenderer renderer;

  void SetUp() override {
    // Per process: other worktrees may run this suite at the same time.
    work = fs::temp_directory_path() / ("toc_shared_page_" + std::to_string(static_cast<long>(getpid()))) /
           testing::UnitTest::GetInstance()->current_test_info()->name();
    std::error_code ec;
    fs::remove_all(work, ec);
    fs::create_directories(work);
  }
  void TearDown() override {
    std::error_code ec;  // Windows keeps a just-closed file busy for a moment; a leftover temp dir is harmless
    fs::remove_all(work, ec);
  }

  // Spine 0 and 2 are plain chapters, one TOC entry each. Spine 1 is a table whose every row has a TOC entry, behind
  // the entry for the file: TOC index 0 | 1, 2 .. kRows + 1 | kRows + 2.
  static constexpr int kRows = 80;
  static constexpr int kTableSpine = 1;
  static constexpr int kFirstOfTable = 1;
  static constexpr int kLastOfTable = kRows + 1;

  std::shared_ptr<Epub> tableBook() const {
    std::string table = "<table>";
    std::vector<std::string> toc = {"c0.xhtml", "c1.xhtml"};
    for (int row = 0; row < kRows; ++row) {
      table += "<tr id=\"" + rowId(row) + "\"><td><p>Row " + std::to_string(row) + "</p></td><td>beside it</td></tr>";
      toc.push_back("c1.xhtml#" + rowId(row));
    }
    table += "</table>";
    toc.push_back("c2.xhtml");
    return writeBook(work, {"<p>Before.</p>", table, "<p>After.</p>"}, toc);
  }

  // The page the entry starts on, from the section's anchor map rather than the boundaries under test.
  static int startPage(const Section& section, const int tocIndex) {
    if (tocIndex == kFirstOfTable) return 0;
    const auto page = section.getPageForAnchor(rowId(tocIndex - kFirstOfTable - 1));
    EXPECT_TRUE(page.has_value()) << "toc " << tocIndex;
    return page ? static_cast<int>(*page) : -1;
  }

  // The last entry of the table's file that starts on `page` or before it; one of the entry before the file's first
  // when there is none.
  static int lastEntryUpTo(const std::vector<int>& starts, const int page) {
    int found = kFirstOfTable - 1;
    for (size_t i = 0; i < starts.size(); ++i) {
      if (starts[i] <= page) found = kFirstOfTable + static_cast<int>(i);
    }
    return found;
  }

  static std::vector<int> startPages(const Section& section) {
    std::vector<int> starts;
    for (int toc = kFirstOfTable; toc <= kLastOfTable; ++toc) starts.push_back(startPage(section, toc));
    return starts;
  }
};

}  // namespace

// The page's entry is the last one that starts on it, whatever the number that do: std::sort keeps up to 16 entries in
// the order it got them and moves equal ones among more.
TEST_F(TocSharedPage, APageBelongsToTheLastOfTheEntriesThatStartOnIt) {
  const auto epub = tableBook();
  const auto p = params();
  Section built(epub, kTableSpine, renderer);
  ASSERT_TRUE(built.createSectionFile(p, {}, /*skipEviction=*/true));
  Section loaded(epub, kTableSpine, renderer);
  ASSERT_TRUE(loaded.loadSectionFile(p));
  ASSERT_GT(loaded.pageCount, 2);

  const std::vector<int> starts = startPages(loaded);
  ASSERT_TRUE(std::is_sorted(starts.begin(), starts.end()));
  ASSERT_GT(std::count(starts.begin(), starts.end(), 1), 16) << "fixture: too few entries share a page";

  for (int page = 0; page < loaded.pageCount; ++page) {
    EXPECT_EQ(loaded.getTocIndexForPage(page), lastEntryUpTo(starts, page)) << "page " << page;
    EXPECT_EQ(built.getTocIndexForPage(page), lastEntryUpTo(starts, page)) << "page " << page;
  }
}

TEST_F(TocSharedPage, PreviousSectionLeavesAPageThatSeveralEntriesStartOn) {
  const auto epub = tableBook();
  Section section(epub, kTableSpine, renderer);
  ASSERT_TRUE(section.createSectionFile(params(), {}, /*skipEviction=*/true));
  ASSERT_GT(section.pageCount, 2);
  const std::vector<int> starts = startPages(section);

  // Every page of the table starts with a row, so each press is one page back, to the last entry on it.
  for (int page = section.pageCount - 1; page > 0; --page) {
    const int target = section.tocIndexBefore(section.getTocIndexForPage(page));
    EXPECT_EQ(target, lastEntryUpTo(starts, page - 1)) << "page " << page;
    EXPECT_EQ(section.getPageForTocIndex(target), std::optional<int>(page - 1)) << "page " << page;
  }
  // From any entry, not only the last on its page.
  for (int toc = kFirstOfTable; toc <= kLastOfTable; ++toc) {
    EXPECT_EQ(section.tocIndexBefore(toc), lastEntryUpTo(starts, starts[toc - kFirstOfTable] - 1)) << "toc " << toc;
  }
}

// The file's entry and its first rows share page 0: the step back is out of the file, to the chapter before it.
TEST_F(TocSharedPage, PreviousSectionFromTheFirstPageGoesToTheEntryBeforeTheFile) {
  const auto epub = tableBook();
  Section section(epub, kTableSpine, renderer);
  ASSERT_TRUE(section.createSectionFile(params(), {}, /*skipEviction=*/true));
  ASSERT_GT(section.getTocIndexForPage(0), kFirstOfTable) << "fixture: page 0 must hold several entries";

  const int target = section.tocIndexBefore(section.getTocIndexForPage(0));
  EXPECT_EQ(target, kFirstOfTable - 1);
  EXPECT_EQ(epub->getSpineIndexForTocIndex(target), kTableSpine - 1);
}

// In the book's first file there is none: a negative index, which the reader takes for the start of the book.
TEST_F(TocSharedPage, PreviousSectionFromTheBooksFirstEntriesNamesNone) {
  const auto epub = writeBook(
      work, {"<table><tr id=\"a\"><td><p>A</p></td></tr><tr id=\"b\"><td><p>B</p></td></tr></table>", "<p>After.</p>"},
      {"c0.xhtml#a", "c0.xhtml#b", "c1.xhtml"});
  Section section(epub, 0, renderer);
  ASSERT_TRUE(section.createSectionFile(params(), {}, /*skipEviction=*/true));
  ASSERT_EQ(section.getPageForTocIndex(0), section.getPageForTocIndex(1)) << "fixture: the rows must share a page";
  ASSERT_EQ(section.getTocIndexForPage(0), 1);
  EXPECT_LT(section.tocIndexBefore(1), 0);
  EXPECT_LT(section.tocIndexBefore(0), 0);
}

TEST_F(TocSharedPage, NextSectionLeavesAPageThatSeveralEntriesStartOn) {
  const auto epub = tableBook();
  Section section(epub, kTableSpine, renderer);
  ASSERT_TRUE(section.createSectionFile(params(), {}, /*skipEviction=*/true));
  ASSERT_GT(section.pageCount, 2);

  for (int page = 0; page + 1 < section.pageCount; ++page) {
    const int target = section.tocIndexAfter(section.getTocIndexForPage(page));
    EXPECT_EQ(section.getPageForTocIndex(target), std::optional<int>(page + 1)) << "page " << page;
  }
  EXPECT_EQ(section.tocIndexAfter(section.getTocIndexForPage(section.pageCount - 1)), kLastOfTable + 1);
}

// "Part One" and "Chapter 1", both the whole of one file: the section keeps no pages for entries without an anchor,
// and the page's entry is the first of them.
TEST_F(TocSharedPage, NextSectionPassesTheOtherEntriesForTheSameFile) {
  const auto epub =
      writeBook(work, {"<p>Before.</p>", "<p>Part One, Chapter 1.</p>", "<p>The rest of it.</p>", "<p>Chapter 2.</p>"},
                {"c0.xhtml", "c1.xhtml", "c1.xhtml", "c1.xhtml", "c3.xhtml", "c3.xhtml"});
  Section first(epub, 1, renderer);
  ASSERT_TRUE(first.createSectionFile(params(), {}, /*skipEviction=*/true));
  const int current = first.getTocIndexForPage(0);
  EXPECT_EQ(current, 1);
  EXPECT_EQ(first.tocIndexAfter(current), 4);
  EXPECT_EQ(first.tocIndexBefore(current), 0);

  // A file without an entry goes on with the one before it, whose entries are passed too: the step is not back to it.
  Section unnamed(epub, 2, renderer);
  ASSERT_TRUE(unnamed.createSectionFile(params(), {}, /*skipEviction=*/true));
  EXPECT_EQ(unnamed.tocIndexAfter(unnamed.getTocIndexForPage(0)), 4);
  EXPECT_EQ(unnamed.tocIndexBefore(unnamed.getTocIndexForPage(0)), 0);
  EXPECT_EQ(Section::tocIndexBefore(*epub, epub->getTocIndexForSpineIndex(2)), 0) << "the same before it is loaded";

  // At the book's end: one past the last entry, which the reader takes for the end of the book.
  Section last(epub, 3, renderer);
  ASSERT_TRUE(last.createSectionFile(params(), {}, /*skipEviction=*/true));
  EXPECT_EQ(last.tocIndexAfter(last.getTocIndexForPage(0)), epub->getTocItemsCount());
}

// An entry whose page the section does not know yet (its build runs) is not passed over: that would leave the file
// with the entry's text unread.
TEST_F(TocSharedPage, NextSectionDoesNotPassAnAnchoredEntryWhosePageIsUnknown) {
  const auto epub = tableBook();
  const Section notBuilt(epub, kTableSpine, renderer);
  ASSERT_EQ(notBuilt.getPageForTocIndex(kFirstOfTable), std::nullopt);
  EXPECT_EQ(notBuilt.tocIndexAfter(notBuilt.getTocIndexForPage(0)), kFirstOfTable + 1);
}

// Where every entry has a page of its own, the steps are to the TOC's neighbours.
TEST_F(TocSharedPage, EntriesWithPagesOfTheirOwnStepToTheirNeighbours) {
  // chapter3.xhtml: one TOC entry for the file plus #the-reef, #the-current and #the-depths.
  constexpr int kChapter3Spine = 6;
  auto epub = std::make_shared<Epub>(std::string(CORPUS_DIR) + "/test_spine_toc_edges.epub", (work / "cache").string());
  ASSERT_TRUE(epub->load(true));
  epub->setupCacheDir();
  Section section(epub, kChapter3Spine, renderer);
  ASSERT_TRUE(section.createSectionFile(params(), {}, /*skipEviction=*/true));

  const int firstToc = epub->getTocIndexForSpineIndex(kChapter3Spine);
  ASSERT_GT(firstToc, 0);
  int lastPage = -1;
  for (int toc = firstToc; toc < firstToc + 4; ++toc) {
    const auto page = section.getPageForTocIndex(toc);
    ASSERT_TRUE(page.has_value()) << "toc " << toc;
    ASSERT_GT(*page, lastPage) << "fixture: toc " << toc << " must have a page of its own";
    lastPage = *page;
    EXPECT_EQ(section.getTocIndexForPage(*page), toc);
    EXPECT_EQ(section.tocIndexBefore(toc), toc - 1);
    EXPECT_EQ(section.tocIndexAfter(toc), toc + 1);
  }
}
