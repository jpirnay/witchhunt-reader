// One page of a chapter laid out again on its own (PagePreview.h), as the reader's Layout panel shows a change: the
// finder names the page's place in the chapter's XHTML, and a Section given it lays out that page and no other. With
// the settings unchanged it must be the page the whole chapter's layout has there, line for line.
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "Epub.h"
#include "Epub/Page.h"
#include "Epub/PagePreview.h"
#include "Epub/Section.h"
#include "GfxRenderer.h"
#include "SyntheticBook.h"
#include "src/activities/reader/LayoutPreviewPages.h"

namespace fs = std::filesystem;

namespace {

Section::BuildParams params(const uint16_t width, const uint16_t height) {
  Section::BuildParams p;
  p.fontId = 1;
  p.lineCompression = TextScale();
  p.viewportWidth = width;
  p.viewportHeight = height;
  p.embeddedStyle = true;
  p.fontSizeNormalization = true;
  return p;
}

void describe(std::ostream& out, const TextBlock& block) {
  for (uint16_t w = 0; w < block.wordCount(); ++w) out << " " << block.wordText(w) << "@" << block.wordXpos(w);
}

std::string describe(const Page& page) {
  std::ostringstream out;
  for (const auto& el : page.elements) {
    out << el->yPos << "," << el->xPos;
    switch (el->getTag()) {
      case TAG_PageLine:
        out << " line";
        describe(out, *static_cast<const PageLine&>(*el).getBlock());
        break;
      case TAG_PageImage:
        out << " image " << static_cast<const PageImage&>(*el).getImageBlock().getWidth();
        break;
      case TAG_PageTable:
        out << " table";
        for (const auto& row : static_cast<const PageTableFragment&>(*el).getRows()) {
          out << " [" << row.height;
          for (const auto& cell : row.cells) {
            out << " |";
            for (const auto& line : cell.lines) describe(out, *line);
          }
          out << "]";
        }
        break;
      case TAG_PageHR:
        out << " rule";
        break;
      case TAG_PageBox:
        out << " box " << static_cast<const PageBox&>(*el).getWidth() << "x"
            << static_cast<const PageBox&>(*el).getHeight() << " top "
            << static_cast<int>(static_cast<const PageBox&>(*el).getEdge(CssBox::Top).width);
        break;
    }
    out << "\n";
  }
  return out.str();
}

// What the page starts with, as the reader asks it (a frame around it is drawn first).
PagePreviewFinder::Starts startsWith(const Page& page) {
  for (const auto& el : page.elements) {
    if (el->getTag() == TAG_PageBox) continue;
    if (el->getTag() == TAG_PageLine) return PagePreviewFinder::Starts::Text;
    if (el->getTag() == TAG_PageTable) return PagePreviewFinder::Starts::Table;
    return PagePreviewFinder::Starts::Other;
  }
  return PagePreviewFinder::Starts::Text;
}

struct Compared {
  int pages = 0;
  int same = 0;
  std::string differences;
};

// Every page of `section` against its preview under the same settings; and laid out otherwise, which must give a page
// that starts at the same text.
void compare(const std::shared_ptr<Epub>& epub, const int spine, GfxRenderer& renderer, Compared& out,
             const std::string& name) {
  // A small page: as many page starts in as many places as the corpus gives.
  const Section::BuildParams p = params(300, 240);
  Section::BuildParams other = params(260, 240);
  other.lineCompression = TextScale::percent(130);
  other.extraParagraphSpacing = true;
  other.hyphenationEnabled = true;
  Section section(epub, spine, renderer);
  ASSERT_TRUE(section.createSectionFile(p, {}, /*skipEviction=*/true)) << name;
  ASSERT_TRUE(section.loadSectionFile(p)) << name;
  for (uint16_t n = 0; n < section.pageCount; ++n) {
    section.currentPage = n;
    const auto page = section.loadPageFromSectionFile();
    ASSERT_TRUE(page) << name;
    const auto offset = section.getVisibleTextOffsetForPage(n);
    ASSERT_TRUE(offset) << name;
    const std::string where = name + " spine " + std::to_string(spine) + " page " + std::to_string(n) + " of " +
                              std::to_string(section.pageCount) + " at " + std::to_string(*offset);
    PagePreview place;
    if (n > 0) {
      PagePreviewFinder finder;
      ASSERT_TRUE(finder.begin(Section::sectionHtmlCachePath(epub->getCachePath(), spine), *offset, startsWith(*page)))
          << where;
      ASSERT_EQ(PagePreviewFinder::Step::Found, finder.step(0)) << where;
      place = finder.found();
      ASSERT_LE(place.offset, *offset) << where;
    }
    {
      Section preview(epub, spine, renderer);
      preview.setPagePreview(&place);
      ASSERT_TRUE(preview.createSectionFile(other, {}, /*skipEviction=*/false)) << where;
      ASSERT_GT(preview.pageCount, 0) << where;
      ASSERT_TRUE(preview.loadPageFromSectionFile()) << where;
      EXPECT_EQ(place.offset, preview.getVisibleTextOffsetForPage(0)) << where;
      EXPECT_GE(place.end, place.offset) << where;
    }
    Section preview(epub, spine, renderer);
    preview.setPagePreview(&place);
    ASSERT_TRUE(preview.createSectionFile(p, {}, /*skipEviction=*/false)) << where;
    const auto shown = preview.loadPageFromSectionFile();
    ASSERT_TRUE(shown) << where;
    const std::string want = describe(*page);
    const std::string got = describe(*shown);
    out.pages++;
    if (want == got) {
      out.same++;
      const uint32_t end =
          n + 1 < section.pageCount ? section.getVisibleTextOffsetForPage(n + 1).value_or(0) : UINT32_MAX;
      EXPECT_EQ(end, place.end) << where;
    } else {
      out.differences += where + "\n--- page\n" + want + "--- preview\n" + got;
    }
  }
}

bool samePlace(const PagePreview& a, const PagePreview& b) {
  if (a.offset != b.offset || a.begin != b.begin || a.tagCount != b.tagCount || a.splitsRow != b.splitsRow)
    return false;
  for (int i = 0; i < a.tagCount; ++i) {
    if (a.tags[i].begin != b.tags[i].begin || a.tags[i].items != b.tags[i].items) return false;
  }
  return true;
}

// The words of `page` in reading order, a table's too, for a text put together from pages.
void addWords(const Page& page, std::vector<std::string>& out) {
  const auto add = [&out](const TextBlock& block) {
    for (uint16_t w = 0; w < block.wordCount(); ++w) out.emplace_back(block.wordText(w));
  };
  for (const auto& el : page.elements) {
    if (el->getTag() == TAG_PageLine) {
      add(*static_cast<const PageLine&>(*el).getBlock());
    } else if (el->getTag() == TAG_PageTable) {
      for (const auto& row : static_cast<const PageTableFragment&>(*el).getRows()) {
        for (const auto& cell : row.cells) {
          for (const auto& line : cell.lines) add(*line);
        }
      }
    }
  }
}

std::string joined(const std::vector<std::string>& words) {
  std::string text;
  for (const std::string& word : words) text += word;
  return text;
}

struct Chains {
  int chains = 0;
  int right = 0;   // the text of the pages is the chapter's, nothing twice and nothing left out
  int met = 0;     // came to a page of the chapter's own
  int ended = 0;   // or to its end first
  int gaveUp = 0;  // a picture, which the reader turns from as before
  int pages = 0;   // laid out alone after the first, over all that met
  int longest = 0;
  std::string differences;
};

// From every page of the chapter laid out as `before`, forward as the reader goes after a change of the layout to
// `after`: the page laid out alone, then each next one from where it ended, until one ends where a page of the new
// layout begins, and that layout's pages from there.
void chain(const std::shared_ptr<Epub>& epub, const int spine, GfxRenderer& renderer, Chains& out,
           const std::string& name) {
  const Section::BuildParams before = params(300, 240);
  Section::BuildParams after = params(260, 240);
  after.lineCompression = TextScale::percent(110);
  Section old(epub, spine, renderer);
  Section chapter(epub, spine, renderer);
  ASSERT_TRUE(old.createSectionFile(before, {}, /*skipEviction=*/true) && old.loadSectionFile(before)) << name;
  ASSERT_TRUE(chapter.createSectionFile(after, {}, /*skipEviction=*/true) && chapter.loadSectionFile(after)) << name;
  const std::string html = Section::sectionHtmlCachePath(epub->getCachePath(), spine);
  std::vector<std::vector<std::string>> own;  // the words of each page of the new layout
  for (uint16_t n = 0; n < chapter.pageCount; ++n) {
    chapter.currentPage = n;
    const auto page = chapter.loadPageFromSectionFile();
    ASSERT_TRUE(page) << name;
    addWords(*page, own.emplace_back());
  }
  const auto ownFrom = [&own](size_t page) {
    std::string text;
    for (; page < own.size(); ++page) text += joined(own[page]);
    return text;
  };
  const std::string whole = ownFrom(0);
  std::vector<std::string> passed;  // the words before the page the chain starts from
  for (uint16_t n = 0; n < old.pageCount; ++n) {
    old.currentPage = n;
    const auto first = old.loadPageFromSectionFile();
    ASSERT_TRUE(first) << name;
    const std::string where = name + " spine " + std::to_string(spine) + " page " + std::to_string(n);
    const std::string head = joined(passed);
    addWords(*first, passed);
    PagePreview place;
    if (n > 0) {
      PagePreviewFinder finder;
      ASSERT_TRUE(finder.begin(html, *old.getVisibleTextOffsetForPage(n), startsWith(*first))) << where;
      ASSERT_EQ(PagePreviewFinder::Step::Found, finder.step(0)) << where;
      place = finder.found();
      if (place.offset != *old.getVisibleTextOffsetForPage(n)) continue;  // a table's row taken whole
    }
    std::vector<std::string> read;
    out.chains++;
    int alone = 0;
    std::string rest;
    for (;; ++alone) {
      ASSERT_LT(alone, 400) << where;
      Section preview(epub, spine, renderer);
      preview.setPagePreview(&place);
      ASSERT_TRUE(preview.createSectionFile(after, {}, /*skipEviction=*/false)) << where;
      const auto page = preview.loadPageFromSectionFile();
      ASSERT_TRUE(page) << where;
      addWords(*page, read);
      if (place.end == UINT32_MAX) {
        out.ended++;
        break;
      }
      constexpr auto starts = PagePreviewFinder::Starts::Text;
      if (!place.endsAtText) {
        out.gaveUp++;
        out.chains--;
        break;
      }
      const uint16_t at = chapter.getPageForVisibleTextOffset(place.end).value_or(0);
      const uint32_t pageStart = chapter.getVisibleTextOffsetForPage(at).value_or(0);
      if (pageStart == place.end) {
        out.met++;
        out.pages += alone;
        out.longest = std::max(out.longest, alone);
        rest = ownFrom(at);
        break;
      }
      PagePreviewFinder onward;
      ASSERT_TRUE(onward.begin(html, place.end, starts, &place)) << where;
      ASSERT_EQ(PagePreviewFinder::Step::Found, onward.step(0)) << where;
      PagePreviewFinder fromStart;
      ASSERT_TRUE(fromStart.begin(html, place.end, starts)) << where;
      ASSERT_EQ(PagePreviewFinder::Step::Found, fromStart.step(0)) << where;
      EXPECT_TRUE(samePlace(fromStart.found(), onward.found())) << where << " after " << alone;
      if (onward.found().offset != place.end) {
        out.gaveUp++;
        out.chains--;
        break;
      }
      place = onward.found();
      const uint32_t nextStart = chapter.getVisibleTextOffsetAfterPage(at).value_or(0);
      switch (LayoutPreviewPages::endingFrom(place.offset, pageStart, nextStart)) {
        case LayoutPreviewPages::Ending::Full:
          break;
        case LayoutPreviewPages::Ending::AtNextPage:
          place.breakAt = nextStart;
          break;
        case LayoutPreviewPages::Ending::Shorter:
          place.shorter = true;
          break;
      }
    }
    if (!rest.empty() || place.end == UINT32_MAX) {
      // A right-to-left line's words are stored as they are drawn, so in an order of its own, and a word wider than the
      // line is cut with a hyphen wherever the line ends: the letters compare.
      const auto letters = [](std::string text) {
        std::erase(text, '-');
        std::sort(text.begin(), text.end());
        return text;
      };
      const std::string text = head + joined(read) + rest;
      if (text == whole || letters(text) == letters(whole)) {
        out.right++;
      } else {
        size_t at = 0;
        while (at < std::min(text.size(), whole.size()) && text[at] == whole[at]) ++at;
        out.differences += where + " after " + std::to_string(alone) + " at " + std::to_string(at) + " of " +
                           std::to_string(head.size()) + "+" + std::to_string(joined(read).size()) + "+" +
                           std::to_string(rest.size()) + "\n--- read\n" + text.substr(at > 30 ? at - 30 : 0, 90) +
                           "\n--- chapter\n" + whole.substr(at > 30 ? at - 30 : 0, 90) + "\n";
      }
    }
  }
}

// `html` as a chapter's file, with the page that starts at `offset` found in it: the text from its place on, and the
// names of the elements open there.
struct Place {
  bool found = false;
  std::string rest;
  std::string open;
  PagePreview preview;
};

Place placeOf(const std::string& html, const uint32_t offset,
              const PagePreviewFinder::Starts starts = PagePreviewFinder::Starts::Text) {
  const fs::path file = fs::temp_directory_path() / ("page_preview_" + std::to_string(getpid()) + ".xhtml");
  std::ofstream(file, std::ios::binary) << html;
  Place place;
  PagePreviewFinder finder;
  if (finder.begin(file.string(), offset, starts)) {
    place.found = finder.step(0) == PagePreviewFinder::Step::Found;
  }
  fs::remove(file);
  if (!place.found) return place;
  place.preview = finder.found();
  place.rest = html.substr(place.preview.begin);
  for (int i = 0; i < place.preview.tagCount; ++i) {
    const uint32_t tag = place.preview.tags[i].begin;
    EXPECT_EQ('<', html[tag]);
    place.open += html.substr(tag + 1, html.find_first_of(" >", tag) - tag - 1) + " ";
  }
  return place;
}

bool begins(const std::string& text, const char* with) { return text.rfind(with, 0) == 0; }

}  // namespace

TEST(PagePreview, IsThePageItselfThroughoutTheCorpus) {
  const fs::path work = fs::temp_directory_path() / ("page_preview_corpus_" + std::to_string(getpid()));
  fs::remove_all(work);
  fs::create_directories(work);
  std::vector<fs::path> books;
  for (const auto& entry : fs::directory_iterator(CORPUS_DIR)) {
    if (entry.path().extension() == ".epub") books.push_back(entry.path());
  }
  std::sort(books.begin(), books.end());
  Compared all;
  for (const fs::path& book : books) {
    auto epub = std::make_shared<Epub>(book.string(), (work / book.stem()).string());
    if (!epub->load(true)) continue;
    epub->setupCacheDir();
    GfxRenderer renderer;
    Compared here;
    for (int spine = 0; spine < epub->getSpineItemsCount(); ++spine) {
      compare(epub, spine, renderer, here, book.stem().string());
      if (HasFatalFailure()) return;
    }
    if (getenv("PREVIEW_DIFFS") && here.same != here.pages) {
      std::cerr << "\n@@ " << book.stem().string() << ": " << here.same << " of " << here.pages << "\n"
                << here.differences;
    }
    all.pages += here.pages;
    all.same += here.same;
  }
  EXPECT_GT(all.pages, 1900);
  // Not the same, with what PREVIEW_DIFFS=1 shows of each: a page inside a paragraph of hundreds of words, whose lines
  // are broken in parts of it that start elsewhere; a table's rows without the header row repeated above them; a
  // picture that shares its place with the one before.
  EXPECT_LE(all.pages - all.same, 85) << "PREVIEW_DIFFS=1 prints them";
  fs::remove_all(work);
}

TEST(PagePreview, LeadsBackToTheChaptersOwnPages) {
  const fs::path work = fs::temp_directory_path() / ("page_preview_chain_" + std::to_string(getpid()));
  fs::remove_all(work);
  fs::create_directories(work);
  std::vector<fs::path> books;
  for (const auto& entry : fs::directory_iterator(CORPUS_DIR)) {
    if (entry.path().extension() == ".epub") books.push_back(entry.path());
  }
  std::sort(books.begin(), books.end());
  Chains all;
  for (const fs::path& book : books) {
    auto epub = std::make_shared<Epub>(book.string(), (work / book.stem()).string());
    if (!epub->load(true)) continue;
    epub->setupCacheDir();
    GfxRenderer renderer;
    for (int spine = 0; spine < epub->getSpineItemsCount(); ++spine) {
      chain(epub, spine, renderer, all, book.stem().string());
      if (HasFatalFailure()) return;
    }
  }
  if (getenv("PREVIEW_DIFFS")) {
    std::cerr << "\n@@ " << all.chains << " chains, " << all.right << " right, " << all.met << " met after "
              << all.pages << " pages, at most " << all.longest << ", " << all.ended << " ended, " << all.gaveUp
              << " gave up\n"
              << all.differences;
  }
  EXPECT_GT(all.chains, 1800);
  // Not the same: a table's header row repeated above its rows on the chapter's page, text of a <style> in the body,
  // which is drawn and not counted, and the marker of an item that starts with a list.
  EXPECT_LE(all.chains - all.right, 5) << "PREVIEW_DIFFS=1 prints them";
  EXPECT_EQ(all.chains, all.met + all.ended);
  EXPECT_LE(all.pages, 2 * all.met) << "pages laid out alone before the chapter's own";
  EXPECT_LE(all.longest, 16);
  fs::remove_all(work);
}

TEST(PagePreviewFinder, NamesTheBlockThatStartsThePage) {
  const std::string html =
      "<html><head><title>T</title><style>p { x: y }</style></head><body><div class=\"a > b\"><p>One two</p>"
      "<p id=\"p2\"><b>Thr</b>ee</p></div></body></html>";
  const Place second = placeOf(html, 6);
  ASSERT_TRUE(second.found);
  EXPECT_TRUE(begins(second.rest, "<p id=\"p2\"><b>Thr"));
  EXPECT_EQ("body div ", second.open);
  EXPECT_EQ(6u, second.preview.offset);
  EXPECT_FALSE(second.preview.fromStart());
}

TEST(PagePreviewFinder, NamesTheTextInsideAParagraph) {
  const std::string html = "<html><body><p>One <i>two three</i> four &amp; &eacute;t&#233; end</p></body></html>";
  const Place word = placeOf(html, 6);  // Onetwo|three
  ASSERT_TRUE(word.found);
  EXPECT_TRUE(begins(word.rest, " three</i>")) << word.rest;
  EXPECT_EQ("body p i ", word.open);
  // An entity counts as the text it stands for (& 1 byte, &eacute; and &#233; 2), and is never cut.
  const Place entity = placeOf(html, 16);  // Onetwothreefour&|
  ASSERT_TRUE(entity.found);
  EXPECT_TRUE(begins(entity.rest, " &eacute;t&#233;")) << entity.rest;
  const Place numeric = placeOf(html, 19);
  ASSERT_TRUE(numeric.found);
  EXPECT_TRUE(begins(numeric.rest, "&#233; end")) << numeric.rest;
}

TEST(PagePreviewFinder, StartsAtTheLineBreakBeforeALine) {
  const std::string html = "<html><body><p>One<br/><span class=\"i\">two</span><br/>three</p><p>four</p></body></html>";
  EXPECT_TRUE(begins(placeOf(html, 3).rest, "<br/><span"));
  EXPECT_EQ("body p ", placeOf(html, 3).open);
  EXPECT_TRUE(begins(placeOf(html, 6).rest, "<br/>three"));
  // One that ends the paragraph before is not the next one's.
  const std::string ends = "<html><body><p>One<br/></p><p>two</p></body></html>";
  EXPECT_TRUE(begins(placeOf(ends, 3).rest, "<p>two"));
  EXPECT_EQ("body ", placeOf(ends, 3).open);
}

TEST(PagePreviewFinder, CountsTheItemsOfTheListsOpen) {
  const std::string html =
      "<html><body><ol start=\"4\"><li>a</li><li>b<ul><li>c</li></ul></li><li>d e</li></ol></body></html>";
  const Place item = placeOf(html, 3);
  ASSERT_TRUE(item.found);
  EXPECT_TRUE(begins(item.rest, "<li>d e"));
  EXPECT_EQ("body ol ", item.open);
  EXPECT_EQ(2, item.preview.tags[1].items);
  const Place inside = placeOf(html, 4);
  EXPECT_EQ("body ol li ", inside.open);
  EXPECT_EQ(2, inside.preview.tags[1].items);
}

TEST(PagePreviewFinder, TakesARowWholeOrWhereItsTextWasCut) {
  const std::string html =
      "<html><body><p>x</p><table><tr><td>a</td><td>b</td></tr><tr><td>c</td><td>d e</td></tr></table></body></html>";
  const Place row = placeOf(html, 4, PagePreviewFinder::Starts::Table);
  ASSERT_TRUE(row.found);
  EXPECT_TRUE(begins(row.rest, "<tr><td>c"));
  EXPECT_EQ("body table ", row.open);
  EXPECT_EQ(3u, row.preview.offset);
  EXPECT_FALSE(row.preview.splitsRow);
  const Place cell = placeOf(html, 4);  // set as paragraphs: the second cell starts the page
  EXPECT_TRUE(begins(cell.rest, "<td>d e"));
  EXPECT_EQ("body table tr ", cell.open);
  EXPECT_EQ(4u, cell.preview.offset);
  EXPECT_TRUE(cell.preview.splitsRow);
}

TEST(PagePreviewFinder, StartsAtAPictureWhereThePageDoes) {
  const std::string html = "<html><body><p>One</p><div><img src=\"a.png\"/></div><p>two</p></body></html>";
  EXPECT_TRUE(begins(placeOf(html, 3, PagePreviewFinder::Starts::Other).rest, "<div><img"));
  EXPECT_TRUE(begins(placeOf(html, 3).rest, "<p>two"));
}

TEST(PagePreviewFinder, FailsPastTheEndAndOnWhatDoesNotParse) {
  EXPECT_FALSE(placeOf("<html><body><p>One</p></body></html>", 3).found);
  EXPECT_FALSE(placeOf("<html><body><p>One</i></p><p>two</p></body></html>", 4).found);
  PagePreviewFinder finder;
  EXPECT_FALSE(finder.begin("/nothing/here.xhtml", 3, PagePreviewFinder::Starts::Text));
}

TEST(PagePreviewFinder, ReadsALongChapterInSteps) {
  std::string html = "<html><body>";
  for (int i = 0; i < 4000; ++i) html += "<p>word word word</p>";
  html += "<p>last</p></body></html>";
  const fs::path file = fs::temp_directory_path() / ("page_preview_steps_" + std::to_string(getpid()) + ".xhtml");
  std::ofstream(file, std::ios::binary) << html;
  const host_clock::Ticking ticking;
  PagePreviewFinder finder;
  ASSERT_TRUE(finder.begin(file.string(), 48000, PagePreviewFinder::Starts::Text));
  int steps = 1;
  while (finder.step(1) == PagePreviewFinder::Step::More) ++steps;
  fs::remove(file);
  EXPECT_GT(steps, 1);
  EXPECT_EQ(html.find("<p>last"), finder.found().begin);
}
