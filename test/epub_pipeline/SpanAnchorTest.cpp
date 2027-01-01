// Cover for ids on <span> in the anchor map.
//
// They used to be left out altogether, to keep converter-injected ids (Kobo's kobo.N.M, one per
// sentence) out of the map. Some books put their note targets on spans, though -- FB2 conversions
// wrap every note in one -- and every jump to such a note missed the map and landed on the
// fallback page, the notes chapter's first. Pinned here: span targets are in the map and name the
// page their note is on, in each shape books use; Kobo's ids stay out; and span ids have a budget
// of their own that leaves the other elements' cap whole.
#include <Arduino.h>
#include <gtest/gtest.h>

#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "Epub.h"
#include "Epub/Page.h"
#include "Epub/Section.h"
#include "GfxRenderer.h"
#include "SyntheticBook.h"
#include "test/shims/HostTempDir.h"

namespace fs = std::filesystem;

namespace {

constexpr int kNotes = 60;

Section::BuildParams params() {
  Section::BuildParams p;
  p.fontId = 0;
  p.lineCompression = TextScale();
  p.extraParagraphSpacing = false;
  p.paragraphAlignment = 0;
  p.viewportWidth = 480;
  p.viewportHeight = 800;
  p.hyphenationEnabled = false;
  p.fontSizeNormalization = false;
  p.embeddedStyle = false;
  p.bionicReadingEnabled = false;
  p.inlineFootnotePreviews = false;
  p.imageRendering = 0;
  return p;
}

// Notes of uneven length, so that some of them start exactly at a page break: that is where an id
// recorded against the wrong line names the wrong page.
std::string filler(const int note) {
  std::string out;
  for (int w = 0; w < (note % 7 + 1) * 9; ++w) out += " word";
  return out;
}

struct SpanAnchorTest : testing::Test {
  fs::path work;
  GfxRenderer renderer;

  void SetUp() override {
    work = hostTempDir() / "span_anchor_test" / testing::UnitTest::GetInstance()->current_test_info()->name();
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override { fs::remove_all(work); }

  std::unique_ptr<Section> build(const std::shared_ptr<Epub>& epub) {
    auto section = std::make_unique<Section>(epub, 0, renderer);
    EXPECT_TRUE(section->createSectionFile(params(), {}, /*skipEviction=*/true));
    EXPECT_TRUE(section->loadSectionFile(params()));
    return section;
  }

  // The page each marker word first appears on.
  static std::map<std::string, int> markerPages(Section& section, const std::string& prefix) {
    std::map<std::string, int> pages;
    for (int pg = 0; pg < section.pageCount; ++pg) {
      section.currentPage = pg;
      const auto page = section.loadPageFromSectionFile();
      EXPECT_TRUE(page) << "page " << pg;
      if (!page) continue;
      for (const auto& el : page->elements) {
        if (el->getTag() != TAG_PageLine) continue;
        const auto& block = static_cast<const PageLine&>(*el).getBlock();
        if (!block || !block->valid()) continue;
        for (uint16_t w = 0; w < block->wordCount(); ++w) {
          const std::string word(block->wordText(w));
          if (word.rfind(prefix, 0) == 0) pages.emplace(word, pg);
        }
      }
    }
    return pages;
  }

  // Every note id must be in the map and name the page its marker word rendered on.
  void expectEveryNoteOnItsPage(const std::string& body, const std::string& marker) {
    auto epub = syntheticBook(work, 0, body);
    const auto section = build(epub);
    ASSERT_GT(section->pageCount, 3) << "the notes must run over several pages";
    const auto pages = markerPages(*section, marker);
    int checked = 0;
    for (int i = 1; i <= kNotes; ++i) {
      const auto seen = pages.find(marker + std::to_string(i));
      ASSERT_NE(seen, pages.end()) << marker << i << " not laid out";
      const auto anchored = section->getPageForAnchor("n" + std::to_string(i));
      ASSERT_TRUE(anchored.has_value()) << "n" << i << " missing from the anchor map";
      EXPECT_EQ(static_cast<int>(*anchored), seen->second) << "n" << i;
      ++checked;
    }
    EXPECT_EQ(checked, kNotes);
  }
};

}  // namespace

// <p><span id="n5">5.</span> Note text</p>: the span opens the note's paragraph.
TEST_F(SpanAnchorTest, ASpanOpeningTheNoteNamesItsPage) {
  std::string body;
  for (int i = 1; i <= kNotes; ++i) {
    body += "<p><span id=\"n" + std::to_string(i) + "\">MARK" + std::to_string(i) + "</span>" + filler(i) + "</p>\n";
  }
  expectEveryNoteOnItsPage(body, "MARK");
}

// <p><span id="n5"/>5. Note text</p>: an empty span as a bare anchor.
TEST_F(SpanAnchorTest, AnEmptyMarkerSpanNamesItsPage) {
  std::string body;
  for (int i = 1; i <= kNotes; ++i) {
    body += "<p><span id=\"n" + std::to_string(i) + "\"></span>MARK" + std::to_string(i) + filler(i) + "</p>\n";
  }
  expectEveryNoteOnItsPage(body, "MARK");
}

// <span id="n5"><div><p>5</p></div><p>Note text</p></span>: the whole note inside the span, as FB2
// conversions write it (crosspoint-reader #3798). The span opens after the previous note's block
// has closed, so the page is the one the note's number lands on, not the previous note's.
TEST_F(SpanAnchorTest, ASpanWrappingTheWholeNoteNamesThePageItOpensOn) {
  std::string body;
  for (int i = 1; i <= kNotes; ++i) {
    body += "<span id=\"n" + std::to_string(i) + "\"><div class=\"title\"><p>NOTE" + std::to_string(i) +
            "</p></div><p>Note" + filler(i) + "</p></span>\n";
  }
  expectEveryNoteOnItsPage(body, "NOTE");
}

// <p><a name="n5"></a>5. Note text</p>: how books from before XHTML name their places.
TEST_F(SpanAnchorTest, ANamedLinkNamesItsPage) {
  std::string body;
  for (int i = 1; i <= kNotes; ++i) {
    body += "<p><a name=\"n" + std::to_string(i) + "\"></a>MARK" + std::to_string(i) + filler(i) + "</p>\n";
  }
  expectEveryNoteOnItsPage(body, "MARK");
}

// Of an id and a name on one link the id counts, and a name on any other element is no place: a form field has one.
TEST_F(SpanAnchorTest, OnlyALinksNameIsAPlaceAndItsIdComesFirst) {
  auto epub =
      syntheticBook(work, 0, "<p><a id=\"by-id\" name=\"by-name\"></a>One</p>\n<p name=\"of-a-paragraph\">Two</p>\n");
  const auto section = build(epub);
  EXPECT_TRUE(section->getPageForAnchor("by-id").has_value());
  EXPECT_FALSE(section->getPageForAnchor("by-name").has_value());
  EXPECT_FALSE(section->getPageForAnchor("of-a-paragraph").has_value());
}

// Kobo's per-sentence ids are bookkeeping, not targets, and stay out of the map.
TEST_F(SpanAnchorTest, KoboSentenceSpansAreNotRecorded) {
  std::string body;
  for (int i = 1; i <= kNotes; ++i) {
    body += "<p id=\"p" + std::to_string(i) + "\"><span class=\"koboSpan\" id=\"kobo." + std::to_string(i) +
            ".1\">Sentence" + filler(i) + "</span></p>\n";
  }
  auto epub = syntheticBook(work, 0, body);
  const auto section = build(epub);
  for (int i = 1; i <= kNotes; ++i) {
    EXPECT_FALSE(section->getPageForAnchor("kobo." + std::to_string(i) + ".1").has_value()) << i;
    EXPECT_TRUE(section->getPageForAnchor("p" + std::to_string(i)).has_value()) << i;
  }
}

// Every id is kept, on spans and on other elements, however many a chapter has: a notes file holds thousands. Those
// past the first 1,024 (512 on spans) were left out once, and a link to one went to the file's first page.
TEST_F(SpanAnchorTest, EveryIdOfAChapterIsKept) {
  constexpr int kIds = 3000;
  std::string body;
  for (int i = 1; i <= kIds; ++i) {
    const std::string n = std::to_string(i);
    body += "<p id=\"b" + n + "\">B" + n + " <span id=\"s" + n + "\">S" + n + "</span></p>\n";
  }
  auto epub = syntheticBook(work, 0, body);
  const auto section = build(epub);
  const auto blocks = markerPages(*section, "B");
  const auto spans = markerPages(*section, "S");
  ASSERT_EQ(static_cast<size_t>(kIds), blocks.size());
  for (const int i : {1, 512, 513, 1024, 1025, 2047, kIds}) {
    const std::string n = std::to_string(i);
    const auto block = section->getPageForAnchor("b" + n);
    ASSERT_TRUE(block.has_value()) << "b" << n;
    EXPECT_EQ(blocks.at("B" + n), *block);
    const auto span = section->getPageForAnchor("s" + n);
    ASSERT_TRUE(span.has_value()) << "s" << n;
    EXPECT_EQ(spans.at("S" + n), *span);
  }
  EXPECT_FALSE(section->getPageForAnchor("b" + std::to_string(kIds + 1)).has_value());
}

// An id between two blocks, after a grid table, a rule or a bordered box (#846). Each lays the paragraph before it out
// without starting a block, so that paragraph's count of tokens stood when the id was queued: the id waited for as
// many tokens more of the next paragraph, a page or more into a long one. It names the page that paragraph starts on.
TEST_F(SpanAnchorTest, AnIdBetweenBlocksAfterATableARuleOrABoxNamesTheNextParagraphsPage) {
  // 600 tokens, more than a page of 480x800 holds: an id counted on from them lands at least a page late.
  const auto paragraph = [](const std::string& marker, const int words) {
    std::string out = "<p>" + marker;
    for (int w = 1; w < words; ++w) out += " word";
    return out + "</p>\n";
  };
  const std::string body = paragraph("LEADA", 600) +
                           "<table><tr><td>cell</td><td>cell</td></tr></table><span id=\"after-table\"></span>" +
                           paragraph("NEXTA", 900) + paragraph("LEADB", 600) + "<hr/><span id=\"after-rule\"></span>" +
                           paragraph("NEXTB", 900) + "<div class=\"box\">" + paragraph("LEADC", 600) +
                           "</div><span id=\"after-box\"></span>" + paragraph("NEXTC", 900);
  const std::string xhtml =
      "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>C"
      "</title><link rel=\"stylesheet\" type=\"text/css\" href=\"style.css\"/></head><body>\n" +
      body + "\n</body></html>\n";
  auto epub = syntheticBookFromDocument(work, 0, xhtml,
                                        {{"style.css", "text/css", ".box { border: 2px solid; padding: 6px; }\n"}});
  Section::BuildParams p = params();
  p.embeddedStyle = true;  // the box is the book's CSS
  Section section(epub, 0, renderer);
  ASSERT_TRUE(section.createSectionFile(p, {}, /*skipEviction=*/true));
  ASSERT_TRUE(section.loadSectionFile(p));
  const auto pages = markerPages(section, "NEXT");
  const std::vector<std::pair<std::string, std::string>> idBeforeMarker = {
      {"after-table", "NEXTA"}, {"after-rule", "NEXTB"}, {"after-box", "NEXTC"}};
  for (const auto& [id, marker] : idBeforeMarker) {
    const auto seen = pages.find(marker);
    ASSERT_NE(seen, pages.end()) << marker << " not laid out";
    const auto anchored = section.getPageForAnchor(id);
    ASSERT_TRUE(anchored.has_value()) << id << " missing from the anchor map";
    EXPECT_EQ(static_cast<int>(*anchored), seen->second) << id;
  }
}
