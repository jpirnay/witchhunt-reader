// Cover for WHICH PAGE lists a footnote link: the page its marker is drawn on (issue #1006).
//
// A link is placed by the parser's count of tokens up to it, and a line counts the tokens it holds. Layout splits a
// token in two -- hyphenation at a line's end, Bionic Reading's bold prefix -- after the link took its count, and each
// part was counted as a token of its own: every split before a link moved the count past it, and a link near a page's
// top was listed on the page before, its own page's list missing it. Seen on the X4 in a Russian book: a page offered
// footnote 888, whose marker was on the next page, and that next page did not list it.
#include <Arduino.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "Epub.h"
#include "Epub/Page.h"
#include "Epub/Section.h"
#include "GfxRenderer.h"
#include "StoredZipWriter.h"

namespace fs = std::filesystem;

namespace {

constexpr int kNoteCount = 60;

std::string freshDir(const std::string& tag) {
  const auto dir = fs::temp_directory_path() / ("footnote_page_test_" + std::to_string(getpid())) / tag;
  fs::remove_all(dir);
  fs::create_directories(dir);
  return dir.string();
}

std::string xhtml(const std::string& body) {
  return "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<html xmlns=\"http://www.w3.org/1999/xhtml\">"
         "<head><title>T</title></head><body>" +
         body + "</body></html>\n";
}

// One long paragraph of long words, a numbered link after every few: the words split at line ends, and the links fall
// all over the paragraph's pages. The numbers are the only digits in the text, so a number on a page is its marker.
std::string makeBook(const std::string& dir) {
  static const char* const kWords[] = {"internationalization", "characteristically", "incomprehensibility",
                                       "telecommunications",   "responsibilities",   "extraordinarily",
                                       "notwithstanding",      "photosynthesis",     "misunderstanding",
                                       "interdisciplinary",    "unconventionality",  "electromagnetic"};
  std::string paragraph = "<p>";
  std::string notes;
  int word = 0;
  for (int n = 1; n <= kNoteCount; ++n) {
    for (int k = 0; k < 4 + n % 3; ++k) {
      paragraph += kWords[word++ % std::size(kWords)];
      paragraph += ' ';
    }
    paragraph += "<a href=\"notes.xhtml#n" + std::to_string(n) + "\">" + std::to_string(n) + "</a> ";
    notes += "<p id=\"n" + std::to_string(n) + "\">Note text.</p>";
  }
  paragraph += "</p>";

  test_zip::StoredZipWriter zip;
  zip.add("mimetype", "application/epub+zip");
  zip.add("META-INF/container.xml",
          "<?xml version=\"1.0\"?>\n"
          "<container version=\"1.0\" xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">"
          "<rootfiles><rootfile full-path=\"content.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles>"
          "</container>\n");
  zip.add(
      "content.opf",
      "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
      "<package xmlns=\"http://www.idpf.org/2007/opf\" version=\"3.0\" unique-identifier=\"id\">"
      "<metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:identifier id=\"id\">footnote-page</dc:identifier>"
      "<dc:title>Footnote Page</dc:title><dc:language>en</dc:language></metadata>"
      "<manifest><item id=\"c\" href=\"chapter.xhtml\" media-type=\"application/xhtml+xml\"/>"
      "<item id=\"n\" href=\"notes.xhtml\" media-type=\"application/xhtml+xml\"/></manifest>"
      "<spine><itemref idref=\"c\"/><itemref idref=\"n\"/></spine></package>\n");
  zip.add("chapter.xhtml", xhtml(paragraph));
  zip.add("notes.xhtml", xhtml(notes));
  const std::string path = dir + "/book.epub";
  zip.write(path);
  return path;
}

Section::BuildParams params(const bool hyphenation, const bool bionic) {
  Section::BuildParams p;
  p.fontId = 0;
  p.lineCompression = TextScale();
  p.extraParagraphSpacing = false;
  p.paragraphAlignment = 0;
  p.viewportWidth = 240;
  p.viewportHeight = 240;
  p.hyphenationEnabled = hyphenation;
  p.fontSizeNormalization = false;
  p.embeddedStyle = false;
  p.bionicReadingEnabled = bionic;
  p.inlineFootnotePreviews = false;
  p.imageRendering = 0;
  return p;
}

struct Layout {
  std::map<std::string, int> markerPage;  // where each number is drawn
  std::map<std::string, int> listedPage;  // which page lists the link with that number
  int splitTokens = 0;                    // tokens that are part of a word: a hyphenated prefix, a bold prefix
};

Layout layOut(const std::string& tag, const bool hyphenation, const bool bionic) {
  const std::string dir = freshDir(tag);
  auto epub = std::make_shared<Epub>(makeBook(dir), dir + "/cache");
  Layout out;
  EXPECT_TRUE(epub->load(true));
  epub->setupCacheDir();
  GfxRenderer renderer;
  Section section(epub, 0, renderer);
  const auto p = params(hyphenation, bionic);
  EXPECT_TRUE(section.createSectionFile(p, {}, /*skipEviction=*/true));
  EXPECT_TRUE(section.loadSectionFile(p));
  EXPECT_GT(section.pageCount, 5) << "the paragraph must run over several pages";
  for (int pg = 0; pg < section.pageCount; ++pg) {
    section.currentPage = pg;
    const auto page = section.loadPageFromSectionFile();
    EXPECT_TRUE(page) << "page " << pg << " failed to load";
    if (!page) continue;
    for (const auto& note : page->footnotes) out.listedPage.emplace(note.number, pg);
    for (const auto& el : page->elements) {
      if (el->getTag() != TAG_PageLine) continue;
      const auto& block = static_cast<const PageLine&>(*el).getBlock();
      if (!block || !block->valid()) continue;
      for (uint16_t w = 0; w < block->wordCount(); ++w) {
        const std::string text(block->wordText(w), block->wordTextLen(w));
        if (!text.empty() && text.find_first_not_of("0123456789") == std::string::npos) {
          out.markerPage.emplace(text, pg);
        } else if (!text.empty() && text.back() == '-') {
          ++out.splitTokens;
        } else if (bionic && (block->wordStyle(w) & EpdFontFamily::BOLD) != 0) {
          ++out.splitTokens;
        }
      }
    }
  }
  return out;
}

void expectEveryLinkOnItsMarkersPage(const Layout& layout) {
  ASSERT_GT(layout.splitTokens, 0) << "the layout split no word: the test proves nothing";
  int wrong = 0;
  for (int n = 1; n <= kNoteCount; ++n) {
    const std::string number = std::to_string(n);
    const auto marker = layout.markerPage.find(number);
    ASSERT_NE(marker, layout.markerPage.end()) << "marker " << n << " not drawn";
    const auto listed = layout.listedPage.find(number);
    ASSERT_NE(listed, layout.listedPage.end()) << "footnote " << n << " listed on no page";
    if (listed->second != marker->second) {
      ++wrong;
      ADD_FAILURE() << "footnote " << n << " is listed on page " << listed->second << " but drawn on page "
                    << marker->second;
    }
  }
  EXPECT_EQ(wrong, 0) << wrong << " of " << kNoteCount << " footnotes listed on the wrong page";
}

}  // namespace

TEST(FootnotePage, AHyphenatedParagraphListsEachLinkOnItsMarkersPage) {
  expectEveryLinkOnItsMarkersPage(layOut("hyphenated", /*hyphenation=*/true, /*bionic=*/false));
}

TEST(FootnotePage, ABionicParagraphListsEachLinkOnItsMarkersPage) {
  expectEveryLinkOnItsMarkersPage(layOut("bionic", /*hyphenation=*/false, /*bionic=*/true));
}

TEST(FootnotePage, APlainParagraphListsEachLinkOnItsMarkersPage) {
  // The layout without a split, which the count always got right: no word here is wider than the line, the one case
  // that splits a word with hyphenation off.
  const Layout layout = layOut("plain", /*hyphenation=*/false, /*bionic=*/false);
  ASSERT_EQ(layout.splitTokens, 0);
  for (int n = 1; n <= kNoteCount; ++n) {
    const std::string number = std::to_string(n);
    ASSERT_NE(layout.markerPage.find(number), layout.markerPage.end());
    ASSERT_NE(layout.listedPage.find(number), layout.listedPage.end());
    EXPECT_EQ(layout.listedPage.at(number), layout.markerPage.at(number)) << "footnote " << n;
  }
}
