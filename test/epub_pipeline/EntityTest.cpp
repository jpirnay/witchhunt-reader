// Characters written as entities in a whole book: "&eacute;" in a picture's alt or a link's title, "&nbsp;" in a note,
// and an '&' that is only an '&'.
//
// The picture lost its file and the link its target, because the tag was taken to end at the entity. A chapter ended at
// "AT&T", and a book's notes at the first "&nbsp;". Each is compared with its twin, which has the characters
// themselves.
#include <gtest/gtest.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "Epub.h"
#include "Epub/FootnotePreviews.h"
#include "Epub/Page.h"
#include "Epub/Section.h"
#include "GfxRenderer.h"
#include "SyntheticBook.h"

namespace fs = std::filesystem;

namespace {

class EntityTest : public testing::Test {
 protected:
  fs::path work;
  int books = 0;

  void SetUp() override {
    work = fs::temp_directory_path() / ("epub_entities_" + std::to_string(static_cast<long>(getpid()))) /
           testing::UnitTest::GetInstance()->current_test_info()->name();
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override {
    std::error_code ec;  // Windows keeps a file that is still open
    fs::remove_all(work, ec);
  }

  std::shared_ptr<Epub> book(const std::string& body) {
    return syntheticBook(work, books++, body, {{"p.png", "image/png", syntheticPngHeader(120, 120)}});
  }

  // Page by page: each line's words, each picture's size, and the links.
  std::vector<std::string> chapter(const std::string& body) {
    Section::BuildParams params;
    params.viewportWidth = 480;
    params.viewportHeight = 800;
    params.lineCompression = TextScale();
    GfxRenderer renderer;
    Section section(book(body), 0, renderer);
    if (!section.createSectionFile(params, {}, /*skipEviction=*/true)) return {"the chapter did not build"};
    if (!section.loadSectionFile(params)) return {"the chapter did not load"};
    std::vector<std::string> out;
    if (section.isSimplified()) out.push_back("simplified");
    for (section.currentPage = 0; section.currentPage < section.pageCount; ++section.currentPage) {
      const auto page = section.loadPageFromSectionFile();
      if (!page) return {"no page"};
      for (const auto& el : page->elements) {
        std::string line = std::to_string(el->xPos) + "," + std::to_string(el->yPos) + ":";
        if (el->getTag() == TAG_PageLine) {
          const TextBlock& block = *static_cast<const PageLine&>(*el).getBlock();
          for (uint16_t w = 0; w < block.wordCount(); ++w) line += ' ' + std::string(block.wordText(w));
        } else {
          line += " element " + std::to_string(static_cast<int>(el->getTag()));
        }
        out.push_back(line);
      }
      for (const FootnoteEntry& note : page->footnotes) {
        out.push_back("link " + std::string(note.number) + " to " + note.href);
      }
    }
    return out;
  }
};

bool holds(const std::vector<std::string>& lines, const std::string& part) {
  for (const auto& line : lines) {
    if (line.find(part) != std::string::npos) return true;
  }
  return false;
}

}  // namespace

TEST_F(EntityTest, APictureAndALinkKeepWhatStandsBehindOne) {
  const auto twin = chapter(
      "<p>Text<a title=\"a\xC2\xA0"
      "b\" href=\"#n1\">1</a> goes on.</p><p><img alt=\"Caf\xC3\xA9\" src=\"p.png\"/></p><p id=\"n1\">Note.</p>");
  EXPECT_TRUE(holds(twin, "link 1 to ")) << "the twin itself has no link";
  EXPECT_TRUE(holds(twin, " element ")) << "the twin itself has no picture";
  EXPECT_EQ(chapter("<p>Text<a title=\"a&nbsp;b\" href=\"#n1\">1</a> goes on.</p>"
                    "<p><img alt=\"Caf&eacute;\" src=\"p.png\"/></p><p id=\"n1\">Note.</p>"),
            twin);
}

TEST_F(EntityTest, AnAmpersandDoesNotEndTheChapter) {
  const auto twin =
      chapter("<p>AT&amp;T, Q &amp; A <a href=\"x?a=1&amp;b=2\">there</a></p><p>The rest of the chapter.</p>");
  EXPECT_TRUE(holds(twin, "AT&T"));
  EXPECT_TRUE(holds(twin, "rest"));
  EXPECT_EQ(chapter("<p>AT&T, Q & A <a href=\"x?a=1&b=2\">there</a></p><p>The rest of the chapter.</p>"), twin);
}

TEST_F(EntityTest, ANoteBehindOneIsStillFound) {
  const auto textOf = [&](const std::string& space) {
    const auto epub = book("<p>One" + space + "two<a epub:type=\"noteref\" href=\"#n1\">1</a>.</p>" +
                           "<aside epub:type=\"footnote\" id=\"n1\"><p>The" + space + "note itself.</p></aside>");
    EXPECT_TRUE(FootnotePreviews::resolveSpine(*epub, 0));
    std::string bytes;
    std::ifstream in(epub->getCachePath() + FootnotePreviews::CACHE_FILENAME, std::ios::binary);
    bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return bytes;
  };
  const std::string twin = textOf("\xC2\xA0");
  EXPECT_NE(twin.find("note itself."), std::string::npos) << "the twin itself has no note";
  EXPECT_EQ(textOf("&nbsp;"), twin);
}
