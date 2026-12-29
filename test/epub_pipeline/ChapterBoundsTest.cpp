// The files the chapter page counter adds up (#325). In #1463 it started again at 1 in the middle of a chapter: the
// contents named the chapter's first file with an anchor, "ch1.xhtml#sect_1".
#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "Epub.h"
#include "StoredZipWriter.h"
#include "src/activities/reader/ChapterBounds.h"

namespace fs = std::filesystem;

namespace {

using Files = std::pair<int, int>;  // first and last

struct ChapterBoundsTest : testing::Test {
  fs::path work;

  void SetUp() override {
    work = fs::temp_directory_path() / ("chapter_bounds_" + std::to_string(getpid()) + "_" +
                                        testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work / "cache");
  }
  void TearDown() override {
    std::error_code ec;  // Windows keeps a just-closed file busy for a moment; a leftover temp dir is harmless
    fs::remove_all(work, ec);
  }

  // A book of `files` files, c0.xhtml, c1.xhtml, ..., whose contents name `toc`. Each file has the places #top, #middle
  // and #late.
  std::shared_ptr<Epub> book(const int files, const std::vector<std::string>& toc) const {
    test_zip::StoredZipWriter zip;
    zip.add("mimetype", "application/epub+zip");
    zip.add("META-INF/container.xml",
            "<?xml version=\"1.0\"?>\n<container version=\"1.0\" "
            "xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\"><rootfiles><rootfile full-path=\"content.opf\" "
            "media-type=\"application/oebps-package+xml\"/></rootfiles></container>\n");
    std::string manifest = "<item id=\"ncx\" href=\"toc.ncx\" media-type=\"application/x-dtbncx+xml\"/>";
    std::string spine;
    for (int i = 0; i < files; ++i) {
      const std::string id = "c" + std::to_string(i);
      manifest += "<item id=\"" + id + "\" href=\"" + id + ".xhtml\" media-type=\"application/xhtml+xml\"/>";
      spine += "<itemref idref=\"" + id + "\"/>";
      zip.add(id + ".xhtml",
              "<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>C</title></head><body><h1 id=\"top\">C</h1>"
              "<p>It rained.</p><h2 id=\"middle\">M</h2><p>All day.</p><p id=\"late\">Then not.</p></body></html>\n");
    }
    std::string points;
    for (size_t i = 0; i < toc.size(); ++i) {
      points += "<navPoint id=\"n" + std::to_string(i) + "\"><navLabel><text>Entry " + std::to_string(i) +
                "</text></navLabel><content src=\"" + toc[i] + "\"/></navPoint>";
    }
    zip.add("toc.ncx", "<ncx xmlns=\"http://www.daisy.org/z3986/2005/ncx/\" version=\"2005-1\"><navMap>" + points +
                           "</navMap></ncx>\n");
    zip.add("content.opf",
            "<package xmlns=\"http://www.idpf.org/2007/opf\" version=\"3.0\" unique-identifier=\"id\"><metadata "
            "xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:identifier id=\"id\">bounds</dc:identifier>"
            "<dc:title>Bounds</dc:title><dc:language>en</dc:language></metadata><manifest>" +
                manifest + "</manifest><spine toc=\"ncx\">" + spine + "</spine></package>\n");
    const std::string path = (work / "book.epub").generic_string();
    zip.write(path);
    auto epub = std::make_shared<Epub>(path, (work / "cache").string());
    EXPECT_TRUE(epub->load(true));
    EXPECT_EQ(epub->getSpineItemsCount(), files);
    EXPECT_EQ(epub->getTocItemsCount(), static_cast<int>(toc.size()));
    return epub;
  }

  // As the reader asks in each file.
  static std::vector<Files> chapters(const Epub& epub) {
    std::vector<Files> out;
    for (int spine = 0; spine < epub.getSpineItemsCount(); ++spine) {
      const auto bounds = ChapterBounds::of(epub, epub.getTocIndexForSpineIndex(spine), spine);
      out.emplace_back(bounds.first, bounds.last);
    }
    return out;
  }
};

TEST_F(ChapterBoundsTest, AChapterIsItsEntrysFileAndThoseThatGoOnWithIt) {
  const auto epub = book(5, {"c0.xhtml", "c1.xhtml", "c4.xhtml"});
  EXPECT_EQ(chapters(*epub), (std::vector<Files>{{0, 0}, {1, 3}, {1, 3}, {1, 3}, {4, 4}}));
}

TEST_F(ChapterBoundsTest, AnEntryWithAnAnchorCountsLikeOneWithout) {
  const auto epub = book(5, {"c0.xhtml#top", "c1.xhtml#top", "c4.xhtml#top"});
  EXPECT_EQ(chapters(*epub), (std::vector<Files>{{0, 0}, {1, 3}, {1, 3}, {1, 3}, {4, 4}}));
}

// The pages before the place have the chapter's title (Section::getTocIndexForPage), and count to it as well.
TEST_F(ChapterBoundsTest, AChapterThatBeginsInsideAFileHasAllOfThatFile) {
  const auto epub = book(6, {"c0.xhtml", "c2.xhtml#middle", "c5.xhtml"});
  EXPECT_EQ(chapters(*epub), (std::vector<Files>{{0, 1}, {0, 1}, {2, 4}, {2, 4}, {2, 4}, {5, 5}}));
}

// Its pages are shared out between the entries, page by page.
TEST_F(ChapterBoundsTest, AFileOfSeveralEntriesStaysByItself) {
  const auto epub = book(5, {"c0.xhtml", "c1.xhtml#top", "c1.xhtml#middle", "c1.xhtml#late", "c4.xhtml"});
  EXPECT_EQ(chapters(*epub), (std::vector<Files>{{0, 0}, {1, 1}, {2, 2}, {3, 3}, {4, 4}}));
}

TEST_F(ChapterBoundsTest, AFileWithAnEntryForItselfAndOneForAPlaceStaysByItself) {
  const auto epub = book(5, {"c0.xhtml", "c1.xhtml", "c1.xhtml#middle", "c4.xhtml"});
  EXPECT_EQ(chapters(*epub), (std::vector<Files>{{0, 0}, {1, 1}, {2, 2}, {3, 3}, {4, 4}}));
}

TEST_F(ChapterBoundsTest, ContentsThatNameFewFilesGroupNone) {
  const auto epub = book(9, {"c0.xhtml#top", "c1.xhtml#top"});
  ASSERT_FALSE(epub->hasReliableToc());
  EXPECT_EQ(chapters(*epub),
            (std::vector<Files>{{0, 0}, {1, 1}, {2, 2}, {3, 3}, {4, 4}, {5, 5}, {6, 6}, {7, 7}, {8, 8}}));
}

// A chapter of a Markdown file is cut where it is too long for one item, at any line: a heading inside an item is an
// entry with an anchor.
TEST_F(ChapterBoundsTest, AMarkdownBookCountsTheItemsOfAHeadingTogether) {
  const auto lines = [](const int count) {
    std::string text;
    for (int i = 0; i < count; ++i) text += "It rained on the town, and on the hills behind it.\n\n";
    return text;
  };
  const std::string path = (work / "Notes.md").generic_string();
  std::ofstream(path, std::ios::binary) << "# One\n\n"
                                        << lines(20) << "# Two\n\n"
                                        << lines(3000) << "## Inside\n\n"
                                        << lines(3000) << "# Three\n\n"
                                        << lines(20);
  const auto epub = std::make_shared<Epub>(path, (work / "cache").string());
  ASSERT_TRUE(epub->load(true, false));
  ASSERT_EQ(epub->getTocItemsCount(), 4);
  ASSERT_TRUE(epub->hasReliableToc());
  const auto inside = epub->getTocItem(2);
  ASSERT_FALSE(inside.anchor.empty());
  const int two = epub->getTocItem(1).spineIndex;
  const int three = epub->getTocItem(3).spineIndex;
  ASSERT_GT(inside.spineIndex, two);
  ASSERT_GT(three, inside.spineIndex + 1) << "goes on in an item without a heading";
  const auto all = chapters(*epub);
  for (int spine = two; spine < inside.spineIndex; ++spine) EXPECT_EQ(all[spine], Files(two, inside.spineIndex - 1));
  for (int spine = inside.spineIndex; spine < three; ++spine)
    EXPECT_EQ(all[spine], Files(inside.spineIndex, three - 1));
  EXPECT_EQ(all[three], Files(three, three));
}

}  // namespace
