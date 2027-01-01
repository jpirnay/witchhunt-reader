// Where a chapter of the contents list starts in a file that holds several: its page starts with its heading, wherever
// in the heading the book puts the place the list names. Older books put it on an <a> inside the heading.
#include <Arduino.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <filesystem>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "Epub.h"
#include "Epub/Page.h"
#include "Epub/PagePreview.h"
#include "Epub/Section.h"
#include "GfxRenderer.h"
#include "StoredZipWriter.h"
#include "SyntheticBook.h"
#include "src/activities/reader/PageStart.h"

namespace fs = std::filesystem;

namespace {

Section::BuildParams params() {
  Section::BuildParams p;
  p.fontId = 0;
  p.lineCompression = TextScale();
  p.paragraphAlignment = 0;
  p.viewportWidth = 480;
  p.viewportHeight = 800;
  p.embeddedStyle = true;
  p.imageRendering = 0;
  return p;
}

const std::string kBefore = "<p>Before the chapter.</p>\n";
const std::string kText = "<p>Text of the chapter.</p>\n<p>More of it.</p>\n";

struct ChapterStartTest : testing::Test {
  fs::path work;
  GfxRenderer renderer;
  std::shared_ptr<Epub> epub;
  std::unique_ptr<Section> section;

  void SetUp() override {
    work = fs::temp_directory_path() / ("chapter_start_" + std::to_string(getpid()) + "_" +
                                        testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override {
    section.reset();
    epub.reset();
    std::error_code ec;  // Windows keeps a just-closed file busy for a moment; a leftover temp dir is harmless
    fs::remove_all(work, ec);
  }

  // A book of one file whose contents list names the file and `places` in it.
  void layOut(const std::string& body, const std::vector<std::string>& places = {"ch3"}) {
    static int number = 0;
    test_zip::StoredZipWriter zip;
    zip.add("mimetype", "application/epub+zip");
    zip.add("META-INF/container.xml",
            "<?xml version=\"1.0\"?>\n<container version=\"1.0\" "
            "xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\"><rootfiles><rootfile full-path=\"content.opf\" "
            "media-type=\"application/oebps-package+xml\"/></rootfiles></container>\n");
    zip.add(
        "content.opf",
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<package xmlns=\"http://www.idpf.org/2007/opf\" version=\"3.0\" "
        "unique-identifier=\"id\"><metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:identifier id=\"id\">"
        "start</dc:identifier><dc:title>Start</dc:title><dc:language>en</dc:language></metadata><manifest>"
        "<item id=\"nav\" href=\"nav.xhtml\" properties=\"nav\" media-type=\"application/xhtml+xml\"/>"
        "<item id=\"c\" href=\"c.xhtml\" media-type=\"application/xhtml+xml\"/>"
        "<item id=\"small\" href=\"small.png\" media-type=\"image/png\"/>"
        "<item id=\"full\" href=\"full.png\" media-type=\"image/png\"/>"
        "<item id=\"line\" href=\"line.png\" media-type=\"image/png\"/></manifest>"
        "<spine><itemref idref=\"c\"/></spine></package>\n");
    std::string nav = "<li><a href=\"c.xhtml\">All</a></li>";
    for (const std::string& place : places) nav += "<li><a href=\"c.xhtml#" + place + "\">" + place + "</a></li>";
    const auto document = [](const std::string& inner) {
      return "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<html xmlns=\"http://www.w3.org/1999/xhtml\" "
             "xmlns:epub=\"http://www.idpf.org/2007/ops\"><head><title>C</title></head><body>" +
             inner + "</body></html>\n";
    };
    zip.add("nav.xhtml", document("<nav epub:type=\"toc\"><ol>" + nav + "</ol></nav>"));
    zip.add("c.xhtml", document(body));
    zip.add("small.png", syntheticPngHeader(200, 100));
    zip.add("full.png", syntheticPngHeader(480, 790));
    zip.add("line.png", syntheticPngHeader(60, 20));  // an ornament, set in the line
    const std::string path = (work / ("book" + std::to_string(++number) + ".epub")).generic_string();
    zip.write(path);
    epub = std::make_shared<Epub>(path, (work / "cache").string());
    ASSERT_TRUE(epub->load(true));
    epub->setupCacheDir();
    section = std::make_unique<Section>(epub, 0, renderer);
    ASSERT_TRUE(section->createSectionFile(params(), {}, /*skipEviction=*/true));
    ASSERT_TRUE(section->loadSectionFile(params()));
  }

  // What page `n` shows: its words, and "(picture)" for one.
  std::string shown(const int n) {
    section->currentPage = n;
    const auto page = section->loadPageFromSectionFile();
    if (!page) return "no page";
    std::string out;
    const auto addLine = [&out](const TextBlock& block) {
      for (uint16_t w = 0; w < block.wordCount(); ++w) out += (out.empty() ? "" : " ") + std::string(block.wordText(w));
    };
    for (const auto& element : page->elements) {
      if (element->getTag() == TAG_PageLine) {
        const auto& block = static_cast<const PageLine&>(*element).getBlock();
        if (block && block->valid()) addLine(*block);
      } else if (element->getTag() == TAG_PageImage) {
        out += out.empty() ? "(picture)" : " (picture)";
      } else if (element->getTag() == TAG_PageTable) {
        for (const auto& row : static_cast<const PageTableFragment&>(*element).getRows()) {
          for (const auto& cell : row.cells) {
            for (const auto& line : cell.lines) addLine(*line);
          }
        }
      }
    }
    return out;
  }

  // The page that shows `word`; the page count where none does.
  int pageOf(const std::string& word) {
    int page = 0;
    while (page < section->pageCount && shown(page).find(word) == std::string::npos) ++page;
    return page;
  }
};

}  // namespace

TEST_F(ChapterStartTest, ItsPageStartsWithItsHeading) {
  const char* const kHeadings[] = {
      "<h2 id=\"ch3\">HEADING</h2>",
      "<a id=\"ch3\"></a><h2>HEADING</h2>",
      "<h2><a id=\"ch3\"></a>HEADING</h2>",
      "<h2><a name=\"ch3\"></a>HEADING</h2>",
      "<h2><a name=\"ch3\">HEADING</a></h2>",
      "<h2><span id=\"ch3\">HEADING</span></h2>",
      "<h2><b><a id=\"ch3\"></a>HEADING</b></h2>",
      "<h2>HEADING<a id=\"ch3\"></a></h2>",
      "<div><h2><a id=\"ch3\"></a>HEADING</h2></div>",
      "<div><a id=\"ch3\"></a><h2>HEADING</h2></div>",
      "<p><a id=\"ch3\"></a><b>HEADING</b></p>",
      "<p><br/><a id=\"ch3\"></a><b>HEADING</b></p>",
      "<div style=\"border: 1px solid; padding: 10px\"><h2><a id=\"ch3\"></a>HEADING</h2></div>",
      "<h2 style=\"border: 1px solid; padding: 10px\"><a id=\"ch3\"></a>HEADING</h2>",
      "<table><tr><td><h2><a id=\"ch3\"></a>HEADING</h2></td></tr></table>",
      "<table><tr><td><a id=\"ch3\"></a>HEADING</td></tr></table>",
  };
  for (const std::string heading : kHeadings) {
    SCOPED_TRACE(heading);
    ASSERT_NO_FATAL_FAILURE(layOut(kBefore + heading + kText));
    ASSERT_EQ(section->pageCount, 2);
    EXPECT_EQ(shown(0), "Before the chapter.");
    EXPECT_EQ(shown(1), "HEADING Text of the chapter. More of it.");
    EXPECT_EQ(section->getPageForAnchor("ch3"), 1);
    EXPECT_EQ(section->getPageForTocIndex(1), 1);
  }
}

// The place at the end of the paragraph before, or of a line of it: the chapter is what comes next.
TEST_F(ChapterStartTest, APlaceBehindTheLastWordIsThatOfWhatFollows) {
  const char* const kBodies[] = {
      "<p>Before the chapter.<a id=\"ch3\"></a></p><h2>HEADING</h2>",
      "<div>Before the chapter.<a id=\"ch3\"></a><h2>HEADING</h2></div>",
      "<div>Before the chapter.<a id=\"ch3\"></a><h2 id=\"other\">HEADING</h2></div>",
      "<p>Before the chapter.<a id=\"ch3\"></a><br/><br/><b>HEADING</b></p>",
      "<p>Before the chapter.<br/><br/><a id=\"ch3\"></a><b>HEADING</b></p>",
      "<p style=\"border: 1px solid\">Before the chapter.<a id=\"ch3\"></a></p><h2>HEADING</h2>",
  };
  for (const std::string body : kBodies) {
    SCOPED_TRACE(body);
    ASSERT_NO_FATAL_FAILURE(layOut(body + kText));
    ASSERT_EQ(section->pageCount, 2);
    EXPECT_EQ(shown(0), "Before the chapter.");
    EXPECT_EQ(shown(1), "HEADING Text of the chapter. More of it.");
    EXPECT_EQ(section->getPageForAnchor("ch3"), 1);
  }
}

// An ornament ends the chapter before, in a paragraph of its own.
TEST_F(ChapterStartTest, APlaceBehindAnOrnamentIsThatOfWhatFollows) {
  const std::string ornament = "<img src=\"line.png\" alt=\"\"/>";
  for (const std::string& pictures : {ornament, ornament + " " + ornament}) {
    SCOPED_TRACE(pictures);
    ASSERT_NO_FATAL_FAILURE(layOut(kBefore + "<p>" + pictures + "<a id=\"ch3\"></a></p><h2>HEADING</h2>" + kText));
    ASSERT_EQ(section->pageCount, 2);
    EXPECT_EQ(shown(1), "HEADING Text of the chapter. More of it.");
    EXPECT_EQ(section->getPageForAnchor("ch3"), 1);
  }
  // An ornament's own id, and one that is no chapter's: the page the ornament is on.
  ASSERT_NO_FATAL_FAILURE(layOut(kBefore + "<p>" + ornament + "<img id=\"fig\" src=\"line.png\" alt=\"\"/>" +
                                 "<a id=\"note\"></a></p><h2 id=\"ch3\">HEADING</h2>" + kText));
  ASSERT_EQ(section->pageCount, 2);
  EXPECT_EQ(section->getPageForAnchor("fig"), 0);
  EXPECT_EQ(section->getPageForAnchor("note"), 0);
  EXPECT_EQ(section->getPageForAnchor("ch3"), 1);
}

// Text straight in the body or a section, its lines ended by <br>, as plain text was once converted.
TEST_F(ChapterStartTest, APlaceInTextOutsideAnyParagraph) {
  const std::string lines = "HEADING<br/>Text of the chapter.<br/>More of it.";
  const std::string bodies[] = {
      "Before the chapter.<br/><a id=\"ch3\"></a>" + lines,
      "Before the chapter.<br/><a name=\"ch3\"></a><b>HEADING</b><br/>Text of the chapter.<br/>More of it.",
      "<section>Before the chapter.<br/><br/><a id=\"ch3\"></a>" + lines + "</section>",
      kBefore + "<section><a id=\"ch3\"></a>" + lines + "</section>",
      // Behind a closed paragraph such text is one of its own (LooseTextTest.cpp).
      "<section>" + kBefore + "<a id=\"ch3\"></a>" + lines + "</section>",
      "<section>" + kBefore + "<span id=\"ch3\">HEADING</span><br/>Text of the chapter.<br/>More of it.</section>",
  };
  for (const std::string& body : bodies) {
    SCOPED_TRACE(body);
    ASSERT_NO_FATAL_FAILURE(layOut(body));
    ASSERT_EQ(section->pageCount, 2);
    EXPECT_EQ(shown(0), "Before the chapter.");
    EXPECT_EQ(shown(1), "HEADING Text of the chapter. More of it.");
    EXPECT_EQ(section->getPageForAnchor("ch3"), 1);
  }

  std::string words;
  for (int i = 0; i < 1500; ++i) words += "word ";
  const std::string ornament = "<img id=\"ch3\" src=\"line.png\" alt=\"\"/>";
  for (const std::string& place :
       {std::string("<a id=\"ch3\"></a>"), std::string("<span id=\"ch3\"></span>"), ornament}) {
    for (const std::vector<std::string>& places : {std::vector<std::string>{"ch3"}, {}}) {
      SCOPED_TRACE(place + (places.empty() ? "" : " in the contents list"));
      ASSERT_NO_FATAL_FAILURE(layOut("<section>" + words + place + "HERE " + words + "</section>" + kText, places));
      int page = 0;
      while (page < section->pageCount && shown(page).find("HERE") == std::string::npos) ++page;
      ASSERT_GT(page, 0);
      ASSERT_LT(page, section->pageCount - 1);
      EXPECT_EQ(section->getPageForAnchor("ch3"), page);
    }
  }
}

// Inside the paragraph's last word, where a converter cut it: that word's, and no chapter starts behind it.
TEST_F(ChapterStartTest, APlaceInsideAWordIsThatWords) {
  for (const std::string word : {"chap<a id=\"ch3\"></a>ter.", "chap<b id=\"ch3\">ter.</b>"}) {
    SCOPED_TRACE(word);
    ASSERT_NO_FATAL_FAILURE(layOut("<p>Before the " + word + "</p>" + kText));
    ASSERT_EQ(section->pageCount, 1);
    EXPECT_EQ(section->getPageForAnchor("ch3"), 0);
  }
}

// A heading of two lines stays whole.
TEST_F(ChapterStartTest, APlaceOnTheHeadingsSecondLineDoesNotCutTheHeading) {
  ASSERT_NO_FATAL_FAILURE(layOut(kBefore + "<h2>PART<br/><a id=\"ch3\"></a>HEADING</h2>" + kText));
  ASSERT_EQ(section->pageCount, 1);
  EXPECT_EQ(shown(0), "Before the chapter. PART HEADING Text of the chapter. More of it.");
  EXPECT_EQ(section->getPageForAnchor("ch3"), 0);

  ASSERT_NO_FATAL_FAILURE(layOut(kBefore + "<h2>PART<a id=\"ch3\"></a><br/>HEADING</h2>" + kText));
  ASSERT_EQ(section->pageCount, 2);
  EXPECT_EQ(shown(1), "PART HEADING Text of the chapter. More of it.");
  EXPECT_EQ(section->getPageForAnchor("ch3"), 1);
}

// Words before and after it in one paragraph: the paragraph is not cut, and the jump goes to the line.
TEST_F(ChapterStartTest, APlaceInRunningTextIsItsLine) {
  std::string words;
  for (int i = 0; i < 1500; ++i) words += "word ";
  ASSERT_NO_FATAL_FAILURE(layOut("<p>" + words + "<a id=\"ch3\"></a>HERE " + words + "</p>" + kText));
  int page = 0;
  while (page < section->pageCount && shown(page).find("HERE") == std::string::npos) ++page;
  ASSERT_GT(page, 0);
  ASSERT_LT(page, section->pageCount - 1);
  EXPECT_EQ(section->getPageForAnchor("ch3"), page);
  EXPECT_EQ(shown(page).rfind("word", 0), 0u) << "the page starts before it, with the text before it";
}

TEST_F(ChapterStartTest, ATitleThatIsAPicture) {
  const char* const kTitles[] = {
      "<h2><a id=\"ch3\"></a><img src=\"full.png\" alt=\"\"/></h2>",
      "<h2><img id=\"ch3\" src=\"full.png\" alt=\"\"/></h2>",
      "<p><img id=\"ch3\" src=\"full.png\" alt=\"\"/></p>",
      "<p id=\"ch3\"><img src=\"full.png\" alt=\"\"/></p>",
      "<div id=\"ch3\"><img src=\"full.png\" alt=\"\"/></div>",
      "<h2><img src=\"full.png\" alt=\"\"/><a id=\"ch3\"></a></h2>",
      "<section><img id=\"ch3\" src=\"full.png\" alt=\"\"/></section>",
      "<hr/><img id=\"ch3\" src=\"full.png\" alt=\"\"/>",
  };
  for (const std::string title : kTitles) {
    SCOPED_TRACE(title);
    ASSERT_NO_FATAL_FAILURE(layOut(kBefore + title + kText));
    ASSERT_EQ(section->pageCount, 3);
    EXPECT_EQ(shown(1), "(picture)");
    EXPECT_EQ(shown(2), "Text of the chapter. More of it.");
    EXPECT_EQ(section->getPageForAnchor("ch3"), 1);
  }
  for (const std::string title : {"<h2><a id=\"ch3\"></a><img src=\"small.png\" alt=\"\"/></h2>",
                                  "<section><img id=\"ch3\" src=\"small.png\" alt=\"\"/></section>"}) {
    SCOPED_TRACE(title);
    ASSERT_NO_FATAL_FAILURE(layOut(kBefore + title + kText));
    ASSERT_EQ(section->pageCount, 2);
    EXPECT_EQ(shown(1), "(picture) Text of the chapter. More of it.");
    EXPECT_EQ(section->getPageForAnchor("ch3"), 1);
  }
}

// A link to a figure, which is no chapter: its page, not that of the text below it.
TEST_F(ChapterStartTest, AFiguresIdNamesItsPage) {
  for (const std::string figure : {"<div id=\"fig\"><img src=\"full.png\" alt=\"\"/></div>",
                                   "<p><a id=\"fig\"></a><img src=\"full.png\" alt=\"\"/></p>",
                                   "<p>See this.<img id=\"fig\" src=\"full.png\" alt=\"\"/></p>",
                                   "<section><img id=\"fig\" src=\"full.png\" alt=\"\"/></section>",
                                   "<hr/><img id=\"fig\" src=\"full.png\" alt=\"\"/>"}) {
    SCOPED_TRACE(figure);
    ASSERT_NO_FATAL_FAILURE(layOut(kBefore + figure + kText));
    ASSERT_EQ(section->pageCount, 3);
    EXPECT_EQ(shown(1), "(picture)");
    EXPECT_EQ(section->getPageForAnchor("fig"), 1);
  }
}

// Two entries of one heading, a part and its first chapter: one page.
TEST_F(ChapterStartTest, TwoPlacesInOneHeadingBreakOnce) {
  ASSERT_NO_FATAL_FAILURE(layOut(kBefore + "<h2 id=\"part\"><a id=\"ch3\"></a><a id=\"ch4\"></a>HEADING</h2>" + kText,
                                 {"part", "ch3", "ch4"}));
  ASSERT_EQ(section->pageCount, 2);
  for (const char* const place : {"part", "ch3", "ch4"}) EXPECT_EQ(section->getPageForAnchor(place), 1) << place;
}

// Several ids in a row before the heading, on elements that open no block: each names the chapter's page, and any of
// them may be the one the contents list names.
TEST_F(ChapterStartTest, EveryIdBeforeTheHeadingNamesItsPage) {
  const char* const kStarts[] = {
      "<a id=\"ch3\"></a><h2 id=\"other\">HEADING</h2>",
      "<a id=\"other\"></a><h2 id=\"ch3\">HEADING</h2>",
      "<a name=\"ch3\"></a><div id=\"other\"><h2>HEADING</h2></div>",
      "<section id=\"ch3\"><h2 id=\"other\">HEADING</h2></section>",
      "<section id=\"ch3\"><span id=\"other\" epub:type=\"pagebreak\" title=\"12\"></span><h2>HEADING</h2></section>",
      "<section id=\"other\"><a id=\"ch3\" epub:type=\"pagebreak\" title=\"12\"></a><h2>HEADING</h2></section>",
      "<span id=\"other\"></span><span id=\"ch3\"></span><h2>HEADING</h2>",
      "<section id=\"ch3\"><article id=\"a\"><a id=\"b\"></a><h2 id=\"other\"><a "
      "id=\"c\"></a>HEADING</h2></article></section>",
  };
  for (const std::string start : kStarts) {
    for (const std::vector<std::string>& places : {std::vector<std::string>{"ch3"}, {"ch3", "other"}}) {
      SCOPED_TRACE(start + (places.size() > 1 ? " both in the contents list" : ""));
      ASSERT_NO_FATAL_FAILURE(layOut(kBefore + start + kText, places));
      ASSERT_EQ(section->pageCount, 2);
      EXPECT_EQ(shown(0), "Before the chapter.");
      EXPECT_EQ(shown(1), "HEADING Text of the chapter. More of it.");
      EXPECT_EQ(section->getPageForAnchor("ch3"), 1);
      EXPECT_EQ(section->getPageForTocIndex(1), 1);
      // And the number of the printed page that starts there.
      EXPECT_FALSE(section->getPrintedPageLabelForPage(0).has_value());
      EXPECT_EQ(section->getPrintedPageLabelForPage(1).value_or("none"),
                start.find("title=\"12\"") == std::string::npos ? "none" : "(12)");
    }
  }
}

// More of them than are held: none is lost, and the chapter still starts on its page.
TEST_F(ChapterStartTest, ALongRunOfIdsBeforeTheHeading) {
  std::string run;
  for (int i = 0; i < 200; ++i) run += "<a id=\"id_number_" + std::to_string(i) + "\"></a>";
  ASSERT_NO_FATAL_FAILURE(layOut(kBefore + "<a id=\"ch3\"></a>" + run + "<h2>HEADING</h2>" + kText));
  ASSERT_EQ(section->pageCount, 2);
  EXPECT_EQ(shown(1), "HEADING Text of the chapter. More of it.");
  EXPECT_EQ(section->getPageForAnchor("ch3"), 1);
  for (const int i : {0, 20, 100, 199}) {
    EXPECT_TRUE(section->getPageForAnchor("id_number_" + std::to_string(i)).has_value()) << i;
  }
  // The contents entry's the last of them.
  ASSERT_NO_FATAL_FAILURE(layOut(kBefore + run + "<a id=\"ch3\"></a><h2>HEADING</h2>" + kText));
  ASSERT_EQ(section->pageCount, 2);
  EXPECT_EQ(shown(1), "HEADING Text of the chapter. More of it.");
  EXPECT_EQ(section->getPageForAnchor("ch3"), 1);
  EXPECT_EQ(section->getPageForTocIndex(1), 1);
}

// The same where the contents list names them all. They are not kept however many there are, but each still waits for
// the line: at the page reached before it, the jump landed on the page before the chapter.
TEST_F(ChapterStartTest, ALongRunOfContentsEntriesBeforeOneLine) {
  std::string run;
  std::vector<std::string> places;
  for (int i = 0; i < 200; ++i) {
    places.push_back("place_number_" + std::to_string(i));
    run += "<a id=\"" + places.back() + "\"></a>";
  }
  const std::string bodies[] = {
      run + "<h2>HEADING</h2>",
      "<h2>" + run + "HEADING</h2>",
      "<div>" + run + "<table><tr><td>HEADING</td></tr></table></div>",
      "<table><tr><td>" + run + "HEADING</td></tr></table>",
      "<table><tr><td rowspan=\"2\">" + run + "HEADING</td></tr></table>",
  };
  for (const std::string& body : bodies) {
    SCOPED_TRACE(body.substr(0, 40));
    ASSERT_NO_FATAL_FAILURE(layOut(kBefore + body + kText, places));
    ASSERT_EQ(pageOf("HEADING"), 1);
    for (int i = 0; i < 200; ++i) {
      ASSERT_EQ(section->getPageForAnchor(places[i]), 1) << places[i];
      ASSERT_EQ(section->getPageForTocIndex(i + 1), 1) << places[i];
    }
  }
  // Nor is one lost that no line comes for: it is on the last page.
  ASSERT_NO_FATAL_FAILURE(layOut(kBefore + kText + run, places));
  for (const std::string& place : places) ASSERT_EQ(section->getPageForAnchor(place), section->pageCount - 1) << place;
}

// A table's rows and cells, with plain text in them: each id names the page of its row, not that of the next.
TEST_F(ChapterStartTest, ATableRowsIdNamesItsPage) {
  std::string table = "<table>";
  for (int i = 0; i < 120; ++i) {
    const std::string n = std::to_string(i);
    table += "<tr id=\"row" + n + "\"><td id=\"cell" + n + "\">R" + n + "x</td><td>beside it</td></tr>";
  }
  ASSERT_NO_FATAL_FAILURE(layOut(kBefore + table + "</table>" + kText, {}));
  ASSERT_GT(section->pageCount, 2);
  for (int i = 0; i < 120; ++i) {
    const std::string n = std::to_string(i);
    int page = 0;
    while (page < section->pageCount && shown(page).find("R" + n + "x") == std::string::npos) ++page;
    EXPECT_EQ(section->getPageForAnchor("row" + n), page) << n;
    EXPECT_EQ(section->getPageForAnchor("cell" + n), page) << n;
  }
}

// A comment that never ends is the end of the chapter, and of the table that is open there with the rows it still
// holds: their ids name the pages those rows come to, and one that waits for what is lost names the last page there is.
TEST_F(ChapterStartTest, TheIdsOfATableTheMarkupBreaksOffIn) {
  const auto rows = [](const int count) {
    std::string out = "<table>";
    for (int i = 0; i < count; ++i) {
      const std::string n = std::to_string(i);
      out += "<tr id=\"row" + n + "\"><td id=\"cell" + n + "\">R" + n + "x</td><td>beside it</td></tr>";
    }
    return out;
  };
  const auto pageWith = [this](const std::string& text) {
    int page = 0;
    while (page < section->pageCount && shown(page).find(text) == std::string::npos) ++page;
    return page;
  };
  const std::string lost = "<!-- </td></tr></table><p>lost</p>";
  // Few enough for one page, and as many as leave the last page's rows waiting nearly none, some and many.
  for (const int count : {1, 20, 40, 41, 42, 43, 44, 45, 70}) {
    for (const std::vector<std::string>& places : {std::vector<std::string>{}, {"last"}}) {
      SCOPED_TRACE(std::to_string(count) + (places.empty() ? "" : ", the last row in the contents list"));
      ASSERT_NO_FATAL_FAILURE(layOut(kBefore + rows(count) + "<tr id=\"last\"><td id=\"in\">LASTx" + lost, places));
      ASSERT_EQ(section->pageCount - 1, pageWith("LASTx"));
      EXPECT_EQ(section->pageCount, pageWith("lost"));
      for (int i = 0; i < count; ++i) {
        const std::string n = std::to_string(i);
        const int page = pageWith("R" + n + "x");
        ASSERT_LT(page, section->pageCount) << n;
        EXPECT_EQ(section->getPageForAnchor("row" + n), page) << n;
        EXPECT_EQ(section->getPageForAnchor("cell" + n), page) << n;
      }
      EXPECT_EQ(section->getPageForAnchor("last"), section->pageCount - 1);
      EXPECT_EQ(section->getPageForAnchor("in"), section->pageCount - 1);
    }
    // The row's cell is lost, and what stood in the row above is not.
    for (const std::string open : {"<tr id=\"last\"><td>", "<tr id=\"last\">", "<tr><td id=\"last\">"}) {
      SCOPED_TRACE(std::to_string(count) + " rows, then " + open);
      ASSERT_NO_FATAL_FAILURE(layOut(kBefore + rows(count) + open + lost, {"last"}));
      EXPECT_LT(pageWith("R" + std::to_string(count - 1) + "x"), section->pageCount);
      const auto page = section->getPageForAnchor("last");
      ASSERT_TRUE(page);
      EXPECT_EQ(*page, section->pageCount - 1);
    }
  }
}

// So does an id outside a table that waits for a block the error takes away.
TEST_F(ChapterStartTest, AnIdBeforeAMarkupErrorNamesTheLastPage) {
  for (const std::string end : {"<a id=\"ch3\"></a><!-- ", "<h2 id=\"ch3\"><!-- </h2>", "<h2 id=\"ch3\"> <!-- </h2>",
                                "<h2 id=\"ch3\"><b><!-- </b></h2>", "<div id=\"ch3\"><p><!-- "}) {
    SCOPED_TRACE(end);
    ASSERT_NO_FATAL_FAILURE(layOut(kBefore + kText + end + "<p>lost</p>"));
    ASSERT_EQ(section->pageCount, 1);
    EXPECT_NE(shown(0).find("More of it."), std::string::npos);
    EXPECT_EQ(section->getPageForAnchor("ch3"), 0);
  }
}

// A contents list that names every row of a table. The table starts a page where its first row is one of them, and is
// not torn into a page for each row, as a grid or as paragraphs (a rowspan, a ninth column).
TEST_F(ChapterStartTest, ATableWhoseRowsAreInTheContentsList) {
  const std::pair<const char*, std::string> kTables[] = {
      {"a grid", ""},
      {"a rowspan", "<td rowspan=\"2\">over</td>"},
      {"nine columns", "<td>1</td><td>2</td><td>3</td><td>4</td><td>5</td><td>6</td><td>7</td><td>8</td>"},
  };
  const std::pair<const char*, const char*> kCells[] = {
      {"<tr id=\"row#\"><td>R#x</td>", "the row"},
      {"<tr><td id=\"row#\">R#x</td>", "the cell"},
      {"<tr><td><a id=\"row#\"></a>R#x</td>", "an anchor"},
      {"<tr><td><p id=\"row#\">R#x</p></td>", "a paragraph"},
      {"<tr><td><section id=\"row#\">R#x</section></td>", "a section"},
  };
  for (const auto& [name, more] : kTables) {
    for (const auto& [cell, element] : kCells) {
      SCOPED_TRACE(std::string(name) + ", the id on " + element);
      std::string table = "<table>";
      std::vector<std::string> places;
      for (char n = '0'; n < '6'; ++n) {
        std::string row = cell;
        std::replace(row.begin(), row.end(), '#', n);
        table += row + more + "</tr>";
        places.push_back(std::string("row") + n);
      }
      ASSERT_NO_FATAL_FAILURE(layOut(kBefore + table + "</table>" + kText, places));
      EXPECT_EQ(shown(0), "Before the chapter.");
      EXPECT_EQ(shown(1).rfind("R0x", 0), 0u) << shown(1);
      EXPECT_LE(section->pageCount, 3) << "nine columns make 54 lines";
      for (char n = '0'; n < '6'; ++n) {
        EXPECT_EQ(section->getPageForAnchor(std::string("row") + n), pageOf(std::string("R") + n + "x")) << n;
      }
    }
  }
  // A book set in a table, a chapter in each row.
  ASSERT_NO_FATAL_FAILURE(layOut(kBefore +
                                     "<table><tr><td rowspan=\"2\"><h2 id=\"ch3\">THREE</h2>Text.</td></tr>"
                                     "<tr><td><h2 id=\"ch4\">FOUR</h2>Text.</td></tr></table>" +
                                     kText,
                                 {"ch3", "ch4"}));
  ASSERT_EQ(section->pageCount, 3);
  EXPECT_EQ(shown(1), "THREE Text.");
  EXPECT_EQ(section->getPageForAnchor("ch4"), 2);
}

// The ids of a cell name the page of its own text where the cells go out as paragraphs, one below the other: not that
// of the long cell before it. Whichever way the row comes to that: a rowspan, more words than a row may hold, a table
// in it.
TEST_F(ChapterStartTest, ACellsIdNamesItsOwnText) {
  std::string words;
  for (int i = 0; i < 1500; ++i) words += "word ";
  const std::string rows[] = {
      "<td>" + words + "</td><td id=\"x\" rowspan=\"2\">HERE</td>",
      "<td>" + words + "</td><td id=\"x\">HERE</td>",
      "<td rowspan=\"2\">" + words + "</td><td id=\"x\">HERE</td>",
      "<td>" + words + "</td><td><a id=\"x\"></a>HERE</td>",
      "<td>" + words + "</td><td><section id=\"x\">HERE</section></td>",
      "<td>" + words + "</td><td><p id=\"x\">HERE</p></td>",
      "<td>" + words + "<p id=\"x\">HERE</p></td>",
      "<td rowspan=\"2\">" + words + "<h2 id=\"x\">HERE</h2></td>",
      "<td>" + words + "<table id=\"x\"><tr><td>HERE</td></tr></table></td>",
      "<td>" + words + "<table><tr><td id=\"x\">HERE</td></tr></table></td>",
  };
  for (const std::string& row : rows) {
    SCOPED_TRACE(row.substr(0, 24) + " .. " + row.substr(row.size() - 48));
    ASSERT_NO_FATAL_FAILURE(layOut(kBefore + "<table><tr>" + row + "</tr></table>" + kText, {}));
    ASSERT_GT(pageOf("HERE"), 0);
    ASSERT_LT(pageOf("HERE"), section->pageCount);
    EXPECT_EQ(section->getPageForAnchor("x"), pageOf("HERE"));
  }
}

// The same for a row that is found out to be none of the grid only once it is whole, its cells waiting till then.
TEST_F(ChapterStartTest, TheIdsOfARowOfNineColumns) {
  std::string table = "<table>";
  for (int row = 0; row < 8; ++row) {
    table += "<tr>";
    for (int column = 0; column < 9; ++column) {
      const std::string n = std::to_string(row * 9 + column);
      table += "<td id=\"cell" + n + "\">C" + n + "x";
      for (int i = 0; i < 25; ++i) table += " word";
      table += "</td>";
    }
    table += "</tr>";
  }
  ASSERT_NO_FATAL_FAILURE(layOut(kBefore + table + "</table>" + kText, {}));
  ASSERT_GT(section->pageCount, 2);
  for (int i = 0; i < 72; ++i) {
    const std::string n = std::to_string(i);
    EXPECT_EQ(section->getPageForAnchor("cell" + n), pageOf("C" + n + "x")) << n;
  }
}

// Wherever in the text an id stands, it names the page of the word behind it, or of the last one where its block ends
// there. The chapter runs over many pages, so each kind comes to stand before, on and behind the end of one.
TEST_F(ChapterStartTest, EveryIdNamesThePageOfItsWord) {
  std::string words;
  for (int i = 0; i < 40; ++i) words += "word ";
  const std::string kinds[] = {
      "<p id=\"i#\">W#x and more</p>",
      "<p>glued<a id=\"i#\"></a>W#x</p>",
      "<p>\xE6\x97\xA5\xE6\x9C\xAC<a id=\"i#\"></a>W#x</p>",
      "<p>" + words + "<span id=\"i#\">W#x</span> " + words + "</p>",
      "<p>" + words + "W#x<a id=\"i#\"></a></p>",
      "<p>" + words + "W#x <a id=\"i#\"></a><br/></p>",
      "<div>text <a id=\"i#\"></a><p>W#x</p></div>",
      "<p id=\"i#\"></p><p>W#x</p>",
      "<p id=\"i#\" style=\"display:none\">hidden</p><p>W#x</p>",
      "<span epub:type=\"pagebreak\" title=\"#\" id=\"i#\"/><p>W#x</p>",
      "<h3><a id=\"i#\"></a>W#x</h3>",
      "<ul><li id=\"i#\">W#x</li></ul>",
      "<table><tr><td>one</td><td>W#x<a id=\"i#\"></a></td></tr></table>",
      "<table><tr><td id=\"i#\">W#x</td><td>" + words + "</td></tr></table>",
      "<table><tr><td rowspan=\"2\">" + words + "</td><td>W#x<a id=\"i#\"></a></td></tr></table>",
      "<p><a id=\"i#\"></a><img src=\"gone.png\" alt=\"W#x\"/></p>",
      "<p>" + words + words + "<a id=\"i#\"></a><img src=\"gone.png\" alt=\"W#x\"/> " + words + "</p>",
      // Drawn as nothing: a mark that sets the direction, a zero-width space, a byte order mark.
      "<p id=\"i#\">&#8207;W#x and more</p>",
      "<p id=\"i#\">&#8203;&#65279; W#x and more</p>",
      "<p id=\"i#\">&#8203;</p><p>W#x</p>",
      // In a cell laid out as paragraphs, and in one of a table in it.
      "<table><tr><td rowspan=\"2\"><p>" + words + "W#x<a id=\"i#\"></a></p><p>next</p></td></tr></table>",
      "<table><tr><td><table><tr><td>W#x<a id=\"i#\"></a></td></tr><tr><td>next</td></tr></table></td></tr></table>",
      // With text the chapter does not have behind the word, or for it.
      "<p>" + words + "<q>W#x<a id=\"i#\"></a></q></p>",
      "<table><tr><td>W#x<a id=\"i#\"></a><img src=\"gone.png\" alt=\"name\"/></td></tr></table>",
      "<table><tr><td><img src=\"gone.png\" alt=\"W#x\"/><a id=\"i#\"></a></td></tr></table>",
      "<table><tr><td rowspan=\"2\"><img src=\"gone.png\" alt=\"W#x\"/><a id=\"i#\"></a></td></tr></table>",
      "<table><tr><td>" + words +
          "</td><td/><td/><td/><td/><td/><td/><td/>"
          "<td id=\"i#\"><img src=\"gone.png\" alt=\"W#x\"/></td></tr></table>",
      // Behind one whose text is on the next page.
      "<p>W#x<img id=\"none#\" src=\"line.png\" hidden=\"\"/><a id=\"i#\"></a></p>",
      // Text behind a closed paragraph, which is one of its own, and the lines of a cell.
      "<div><p>before</p><a id=\"i#\"></a>W#x and more</div>",
      "<div><p>before</p>W#x<a id=\"i#\"></a></div>",
      "<table><tr><td>one<br/><a id=\"i#\"></a>W#x</td><td>" + words + "</td></tr></table>",
      "<table><tr><td rowspan=\"2\"><p>" + words + "</p><a id=\"i#\"></a>W#x</td></tr></table>",
      // A cell's picture goes under its text.
      "<table><tr><td rowspan=\"2\"><img id=\"picture#\" src=\"small.png\"/><p id=\"i#\">W#x</p></td></tr></table>",
  };
  constexpr int kRounds = 40;
  std::string body;
  std::vector<std::string> made;
  for (int round = 0; round < kRounds; ++round) {
    for (const std::string& kind : kinds) {
      std::string one = kind;
      for (size_t at = 0; (at = one.find('#', at)) != std::string::npos; ++at) {
        if (at == 0 || one[at - 1] != '&') one.replace(at, 1, std::to_string(made.size()));  // not in "&#8203;"
      }
      made.push_back(one);
      body += one + "\n";
    }
    for (int i = 0; i < round % 3; ++i) body += "<p>between</p>\n";
  }
  ASSERT_NO_FATAL_FAILURE(layOut(body, {}));
  ASSERT_GT(section->pageCount, kRounds);
  std::vector<std::string> pages;
  for (int page = 0; page < section->pageCount; ++page) pages.push_back(shown(page));
  std::vector<bool> firstOfPage(std::size(kinds));
  for (size_t i = 0; i < made.size(); ++i) {
    const std::string number = std::to_string(i);
    const auto shows = std::find_if(pages.begin(), pages.end(), [&](const std::string& page) {
      return page.find("W" + number + "x") != std::string::npos;
    });
    ASSERT_NE(shows, pages.end()) << made[i];
    EXPECT_EQ(section->getPageForAnchor("i" + number), shows - pages.begin()) << made[i].substr(0, 60);
    if (shows->rfind("W" + number + "x", 0) == 0) firstOfPage[i % std::size(kinds)] = true;
  }
  EXPECT_GE(std::count(firstOfPage.begin(), firstOfPage.end(), true), 4) << "too few of them opened a page";

  // While the chapter is laid out the answer is the same as soon as there is one.
  std::vector<std::optional<uint16_t>> laidOut;
  for (size_t i = 0; i < made.size(); ++i) laidOut.push_back(section->getPageForAnchor("i" + std::to_string(i)));
  section.reset();
  Section live(epub, 0, renderer);
  size_t known = 0;
  auto step = Section::BuildStep::More;
  {
    const host_clock::Ticking tick(1);
    for (int i = 0; i < 200000 && step == Section::BuildStep::More; ++i) {
      step = live.stepSectionBuild(params(), /*budgetMs=*/1, {}, /*skipEviction=*/true);
      while (live.hasActiveBuild() && known < made.size()) {
        const auto page = live.activeBuildPageForAnchor("i" + std::to_string(known));
        if (!page) break;
        EXPECT_EQ(page, laidOut[known]) << made[known].substr(0, 60);
        ++known;
      }
    }
  }
  ASSERT_EQ(step, Section::BuildStep::Done);
  EXPECT_GT(known, made.size() * 9 / 10);
}

// A <section> in a cell opens no block that would take its id: it is in this row, not in the next.
TEST_F(ChapterStartTest, ASectionInACellIsInItsRow) {
  std::string table = "<table>";
  for (int i = 0; i < 120; ++i) {
    const std::string n = std::to_string(i);
    table += "<tr><td><section id=\"s" + n + "\">R" + n + "x</section></td><td>beside it</td></tr>";
  }
  ASSERT_NO_FATAL_FAILURE(layOut(kBefore + table + "</table>" + kText, {}));
  ASSERT_GT(section->pageCount, 2);
  for (int i = 0; i < 120; ++i) {
    const std::string n = std::to_string(i);
    EXPECT_EQ(section->getPageForAnchor("s" + n), pageOf("R" + n + "x")) << n;
  }
}

// A style sheet or a script in the text is not shown: it was printed on the page.
TEST_F(ChapterStartTest, AStyleSheetOrAScriptInTheTextIsNotShown) {
  for (const std::string code :
       {"<style>.a { color: red; }</style>", "<STYLE type=\"text/css\">.a { color: red; }</STYLE>",
        "<script>var a = 1;</script>", "<script src=\"a.js\"/>"}) {
    SCOPED_TRACE(code);
    ASSERT_NO_FATAL_FAILURE(layOut(
        code + "<p>One" + code + " word.</p>" + code + "<table><tr><td>" + code + "Cell</td></tr></table><p>End.</p>",
        {}));
    ASSERT_EQ(section->pageCount, 1);
    EXPECT_EQ(shown(0), "One word. Cell End.");
  }
}

// Word processors set an empty line above a heading. Alone on its page it is not left behind as a blank one.
TEST_F(ChapterStartTest, ABlankLineAloneIsNoPage) {
  for (const std::string heading :
       {"<h2 id=\"ch3\">HEADING</h2>", "<h2><a id=\"ch3\"></a>HEADING</h2>", "<h2><a name=\"ch3\"></a>HEADING</h2>"}) {
    SCOPED_TRACE(heading);
    ASSERT_NO_FATAL_FAILURE(layOut("<p>&#160;</p><p>&#160;&#160;</p>" + heading + kText));
    ASSERT_EQ(section->pageCount, 1);
    EXPECT_EQ(section->getPageForAnchor("ch3"), 0);
  }
  // A line to write on, or a picture, is something to see.
  for (const std::string before : {"<p><u>&#160;&#160;&#160;</u></p>", "<p><img src=\"small.png\" alt=\"\"/></p>"}) {
    SCOPED_TRACE(before);
    ASSERT_NO_FATAL_FAILURE(layOut(before + "<h2 id=\"ch3\">HEADING</h2>" + kText));
    EXPECT_EQ(section->pageCount, 2);
    EXPECT_EQ(section->getPageForAnchor("ch3"), 1);
  }
}

// A frame opens before the place inside it is read, on the page before: its space above goes over with it, as that of
// a heading with no frame does.
TEST_F(ChapterStartTest, AFramedHeadingKeepsTheSpaceAboveIt) {
  for (const std::string frame : {"", "; border: 1px solid; padding: 10px"}) {
    SCOPED_TRACE(frame);
    ASSERT_NO_FATAL_FAILURE(
        layOut(kBefore + "<h2 style=\"margin-top: 80px" + frame + "\"><a id=\"ch3\"></a>HEADING</h2>" + kText));
    ASSERT_EQ(section->pageCount, 2);
    section->currentPage = 1;
    const auto page = section->loadPageFromSectionFile();
    ASSERT_TRUE(page);
    ASSERT_FALSE(page->elements.empty());
    EXPECT_EQ(page->elements[0]->yPos, 80);
  }
}

// The page laid out alone, after a change of size, stands where it will stand in the whole chapter.
TEST_F(ChapterStartTest, ThePageLaidOutAloneIsTheSame) {
  const std::string heading = "<h2 style=\"margin-top: 80px\">HEADING</h2>";
  const std::string bodies[] = {
      kBefore + "<h2 style=\"margin-top: 80px\" id=\"ch3\">HEADING</h2>",
      kBefore + "<h2 style=\"margin-top: 80px\"><a id=\"ch3\"></a>HEADING</h2>",
      kBefore + "<h2 style=\"margin-top: 80px; border: 1px solid; padding: 10px\"><a id=\"ch3\"></a>HEADING</h2>",
      kBefore + "<h2 style=\"margin-top: 80px; border: 1px solid; padding: 10px\" id=\"ch3\">HEADING</h2>",
      kBefore +
          "<div style=\"margin-top: 30px; border: 1px solid; padding: 10px\"><h2 style=\"margin-top: 80px\">"
          "<a id=\"ch3\"></a>HEADING</h2></div>",
      // The break comes of what is on the page before.
      "<p>Before the chapter.<a id=\"ch3\"></a></p>" + heading,
      "<p>Before the chapter.<a id=\"ch3\"></a></p><div style=\"margin-top: 30px\">" + heading + "</div>",
      "<p style=\"page-break-after: always\">Before the chapter.</p>" + heading,
      // Blank lines go with the heading they stand above.
      "<p>Before the chapter.<a id=\"ch3\"></a><br/><b>HEADING</b></p>",
      "<p>Before the chapter.<a id=\"ch3\"></a><br/><br/><b>HEADING</b></p>",
      "<p>Before the chapter.<br/><br/><br/><a id=\"ch3\"></a><b>HEADING</b></p>",
      "<p>Before the chapter.<i><br/></i><br/><a id=\"ch3\"></a><b>HEADING</b></p>",
      kBefore + "<br/><h2 style=\"margin-top: 80px\" id=\"ch3\">HEADING</h2>",
      kBefore + "<br/><br/><h2 style=\"margin-top: 80px\" id=\"ch3\">HEADING</h2>",
      "<p style=\"page-break-after: always\">Before the chapter.</p><br/><br/>" + heading,
      // A space that leaves the heading no room gives way to it.
      kBefore + "<h2 style=\"margin-top: 900px\" id=\"ch3\">HEADING</h2>",
      kBefore + "<h2 style=\"margin-top: 900px; border: 1px solid; padding: 10px\" id=\"ch3\">HEADING</h2>",
      kBefore + "<div style=\"margin-top: 900px\" id=\"ch3\"><img src=\"small.png\" alt=\"\"/></div>",
      // The space above what is no text, and the paragraph after it.
      kBefore + "<div style=\"margin-top: 80px\" id=\"ch3\"><hr/></div>",
      kBefore + "<div style=\"margin-top: 80px\" id=\"ch3\"><table><tr><td>one</td></tr></table></div>",
      kBefore + "<div style=\"margin-top: 80px\" id=\"ch3\"><img src=\"small.png\" alt=\"\"/></div>",
  };
  for (const std::string& body : bodies) {
    SCOPED_TRACE(body);
    ASSERT_NO_FATAL_FAILURE(layOut(body + kText));
    ASSERT_EQ(section->pageCount, 2);
    section->currentPage = 1;
    const auto page = section->loadPageFromSectionFile();
    ASSERT_TRUE(page);
    PagePreviewFinder finder;
    ASSERT_TRUE(finder.begin(Section::sectionHtmlCachePath(epub->getCachePath(), 0),
                             *section->getVisibleTextOffsetForPage(1), PageStart(*page).starts, nullptr,
                             page->startsAtBreak));
    ASSERT_EQ(PagePreviewFinder::Step::Found, finder.step(0));
    PagePreview place = finder.found();
    Section preview(epub, 0, renderer);
    preview.setPagePreview(&place);
    ASSERT_TRUE(preview.createSectionFile(params(), {}, /*skipEviction=*/false));
    const auto alone = preview.loadPageFromSectionFile();
    ASSERT_TRUE(alone);
    ASSERT_EQ(alone->elements.size(), page->elements.size());
    for (size_t i = 0; i < page->elements.size(); ++i)
      EXPECT_EQ(alone->elements[i]->yPos, page->elements[i]->yPos) << i;

    // Turned on to from the page before, laid out alone as well.
    PagePreview before;
    Section first(epub, 0, renderer);
    first.setPagePreview(&before);
    ASSERT_TRUE(first.createSectionFile(params(), {}, /*skipEviction=*/false));
    EXPECT_TRUE(before.endsAtBreak);
  }
}
