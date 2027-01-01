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
#include "src/activities/reader/EpubNavigationTarget.h"
#include "src/activities/reader/LayoutPreviewPages.h"
#include "src/activities/reader/PageStart.h"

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

struct Compared {
  int pages = 0;
  int same = 0;
  int notFound = 0;  // of those pages: the reader has no place for it, and lays the chapter out at each change
  std::string differences;
};

// Every page of `section` against its preview under the same settings; and laid out otherwise, which must give a page
// that starts at the same text.
void compare(const std::shared_ptr<Epub>& epub, const int spine, GfxRenderer& renderer, Compared& out,
             const std::string& name, const bool pageFill = false) {
  // A small page: as many page starts in as many places as the corpus gives.
  Section::BuildParams p = params(300, 240);
  p.pageFill = pageFill;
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
      // As EpubReaderActivity::beginPreview and lookForPreviewPlace have it.
      const PageStart start(*page);
      const bool canBeFound =
          start.starts != PagePreviewFinder::Starts::Other || EpubNavigationTarget::isFirstAfterText(section);
      if (canBeFound) {
        PagePreviewFinder finder;
        ASSERT_TRUE(finder.begin(Section::sectionHtmlCachePath(epub->getCachePath(), spine), *offset, start.starts,
                                 nullptr, page->startsAtBreak))
            << where;
        ASSERT_EQ(PagePreviewFinder::Step::Found, finder.step(0)) << where;
        place = finder.found();
        ASSERT_LE(place.offset, *offset) << where;
      }
      if (!canBeFound || start.losesPicture(place)) {
        out.pages++;
        out.notFound++;
        if (getenv("PREVIEW_DIFFS")) out.differences += where + "\n--- no place\n" + describe(*page);
        continue;
      }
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
  if (a.offset != b.offset || a.begin != b.begin || a.tagCount != b.tagCount || a.splitsRow != b.splitsRow ||
      a.startsAtBreak != b.startsAtBreak || a.atLineEnd != b.atLineEnd || a.opensParagraph != b.opensParagraph) {
    return false;
  }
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
      ASSERT_TRUE(finder.begin(html, *old.getVisibleTextOffsetForPage(n), PageStart(*first).starts, nullptr,
                               first->startsAtBreak))
          << where;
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
      if (place.end > 0 && chapter.getPageForVisibleTextOffset(place.end - 1) != at) {
        out.met++;
        out.pages += alone;
        out.longest = std::max(out.longest, alone);
        rest = ownFrom(at);
        break;
      }
      PagePreviewFinder onward;
      ASSERT_TRUE(onward.begin(html, place.end, starts, &place, place.endsAtBreak)) << where;
      ASSERT_EQ(PagePreviewFinder::Step::Found, onward.step(0)) << where;
      PagePreviewFinder fromStart;
      const PagePreview start;
      ASSERT_TRUE(fromStart.begin(html, place.end, starts, &start, place.endsAtBreak)) << where;
      ASSERT_EQ(PagePreviewFinder::Step::Found, fromStart.step(0)) << where;
      EXPECT_TRUE(samePlace(fromStart.found(), onward.found())) << where << " after " << alone;
      if (onward.found().offset != place.end ||
          !LayoutPreviewPages::movesOn(place.offset, onward.found().offset, onward.found().pastPicture)) {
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

// `html` as a chapter's file, with the page that starts at `offset` found in it, read on from `from` where given: the
// text from its place on, and the names of the elements open there.
struct Place {
  bool found = false;
  std::string rest;
  std::string open;
  PagePreview preview;
};

Place placeOf(const std::string& html, const uint32_t offset,
              const PagePreviewFinder::Starts starts = PagePreviewFinder::Starts::Text,
              const PagePreview* const from = nullptr, const bool atBreak = false) {
  const fs::path file = fs::temp_directory_path() / ("page_preview_" + std::to_string(getpid()) + ".xhtml");
  std::ofstream(file, std::ios::binary) << html;
  Place place;
  {
    PagePreviewFinder finder;  // closes the file, which Windows does not delete open
    if (finder.begin(file.string(), offset, starts, from, atBreak)) {
      place.found = finder.step(0) == PagePreviewFinder::Step::Found;
    }
    if (place.found) place.preview = finder.found();
  }
  fs::remove(file);
  if (!place.found) return place;
  place.rest = html.substr(place.preview.begin);
  for (int i = 0; i < place.preview.tagCount; ++i) {
    const uint32_t tag = place.preview.tags[i].begin;
    EXPECT_EQ('<', html[tag]);
    place.open += html.substr(tag + 1, html.find_first_of(" >", tag) - tag - 1) + " ";
  }
  return place;
}

bool begins(const std::string& text, const char* with) { return text.rfind(with, 0) == 0; }

// The page of text at `offset`, looked for as the reader does from the page of the picture before that text: the place
// of the picture's page first, then read on from there. The chapter read from its start has to give the same.
Place afterThePicture(const std::string& html, const uint32_t offset) {
  const Place picture = placeOf(html, offset, PagePreviewFinder::Starts::Other);
  EXPECT_TRUE(picture.found) << html;
  const Place text = placeOf(html, offset, PagePreviewFinder::Starts::Text, &picture.preview);
  EXPECT_TRUE(text.found) << html;
  const Place fromStart = placeOf(html, offset);
  EXPECT_TRUE(fromStart.found) << html;
  EXPECT_TRUE(samePlace(fromStart.preview, text.preview)) << html << "\n" << fromStart.rest << "\n" << text.rest;
  EXPECT_EQ(fromStart.preview.pastPicture, text.preview.pastPicture) << html;
  return text;
}

std::string document(const std::string& body) { return "<html><body>" + body + "</body></html>"; }

}  // namespace

namespace {
void compareTheCorpus(const bool pageFill) {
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
      compare(epub, spine, renderer, here, book.stem().string(), pageFill);
      if (testing::Test::HasFatalFailure()) return;
    }
    if (getenv("PREVIEW_DIFFS") && here.same != here.pages) {
      std::cerr << "\n@@ " << book.stem().string() << ": " << here.same << " of " << here.pages << "\n"
                << here.differences;
    }
    all.pages += here.pages;
    all.same += here.same;
    all.notFound += here.notFound;
  }
  EXPECT_GT(all.pages, 1900);
  // Not the same, with what PREVIEW_DIFFS=1 shows of each: a page inside a paragraph of hundreds of words, whose lines
  // are broken in parts of it that start elsewhere; a table's rows without the header row repeated above them; a
  // picture that shares its place with the one before.
  EXPECT_LE(all.pages - all.same, 85) << "PREVIEW_DIFFS=1 prints them";
  fs::remove_all(work);
}
}  // namespace

TEST(PagePreview, IsThePageItselfThroughoutTheCorpus) { compareTheCorpus(/*pageFill=*/false); }
TEST(PagePreview, IsThePageItselfWithPageFillThroughoutTheCorpus) { compareTheCorpus(/*pageFill=*/true); }

// The lines of a table's cells: in a grid, whose rows a page has whole, and in rows set as paragraphs, whose lines the
// pages are cut between. The preview starts at any of them, and has to break the cell where the page does.
TEST(PagePreview, BreaksATablesCellsWhereThePageDoes) {
  const fs::path work = fs::temp_directory_path() / ("page_preview_cells_" + std::to_string(getpid()));
  fs::remove_all(work);
  fs::create_directories(work);
  const auto numbered = [](const int count, const std::string& start, const std::string& end) {
    std::string out;
    for (int i = 0; i < count; ++i) out += start + "l" + std::to_string(i) + " a line of its own" + end;
    return out;
  };
  const std::string breaks = numbered(3, "", "<br/>");
  const std::string blocks = numbered(3, "<p>", "</p>");
  const std::string rows = "<tr><td>" + breaks + "</td><td>" + blocks + "</td></tr>";
  const std::string mixed = numbered(45, "<p>", "<br/>and more of it</p>");
  struct Case {
    std::string name;
    std::string body;
  };
  const std::vector<Case> cases = {
      {"grid", "<table>" + rows + rows + rows + rows + rows + "</table>"},
      {"breaks past the row's limit", "<table><tr><td>a</td><td>" + numbered(90, "", "<br/>") + "</td></tr></table>"},
      {"blocks past the row's limit", "<table><tr><td>a</td><td>" + numbered(90, "<p>", "</p>") + "</td></tr></table>"},
      {"both", "<table><tr><td>" + mixed + "</td><td>b</td></tr></table>"},
      {"a row too tall for the page", "<table><tr><td>a</td><td>" + numbered(20, "<p>", "</p>") + "</td></tr></table>"},
      {"a table in a cell", "<table><tr><td>a<table><tr><td>" + numbered(40, "", "<br/>") + "</td><td>" +
                                numbered(40, "<div>", "</div>") + "</td></tr></table></td></tr></table>"},
      {"a pre in a cell", "<table><tr><td><pre>" + numbered(60, "  ", "\n") + "</pre></td></tr></table>"},
  };
  for (size_t c = 0; c < cases.size(); ++c) {
    const auto epub = syntheticBook(work, static_cast<int>(c), "<p>before</p>" + cases[c].body + "<p>after</p>");
    GfxRenderer renderer;
    Compared here;
    compare(epub, 0, renderer, here, cases[c].name);
    if (HasFatalFailure()) return;
    EXPECT_GT(here.pages, 1) << cases[c].name;
    EXPECT_EQ(here.pages, here.same) << here.differences;
  }
  fs::remove_all(work);
}

// A small picture is set in the line of its text (takesLineImage), and a page's first line can begin with one straight
// in a container, after the container's paragraphs or before them. Some of these containers start a block in the layout
// and some do not (BLOCK_TAGS, INSET_CONTAINER_TAGS); the finder has one list for both.
TEST(PagePreview, KeepsTheSmallPictureItsFirstLineBeginsWith) {
  const fs::path work = fs::temp_directory_path() / ("page_preview_small_" + std::to_string(getpid()));
  fs::remove_all(work);
  fs::create_directories(work);
  const std::vector<SyntheticFile> files = {{"i.png", "image/png", syntheticPngHeader(20, 20)}};
  const std::string small = "<img src=\"i.png\" alt=\"i\"/>";
  const auto paragraphs = [](const int count) {
    std::string out;
    for (int i = 1; i <= count; ++i) out += "<p>l" + std::to_string(i) + "</p>";
    return out;
  };
  struct Case {
    std::string name;
    std::string body;
  };
  std::vector<Case> cases;
  for (const char* const tag : {"section", "article", "aside", "main", "div", "blockquote"}) {
    const std::string open = std::string("<") + tag + ">";
    const std::string close = std::string("</") + tag + ">";
    // Ten lines a page: at the end of the first one, at the start of the second and in its first lines.
    for (int before = 9; before <= 12; ++before) {
      const std::string count = std::to_string(before);
      cases.push_back({std::string(tag) + " after " + count + " of its own",
                       open + paragraphs(before) + small + " bbb ccc" + close + "<p>ddd</p>"});
      cases.push_back({std::string(tag) + " begins with it after " + count,
                       paragraphs(before) + open + small + " bbb ccc" + close + "<p>ddd</p>"});
      cases.push_back({std::string(tag) + " after " + count + " in an element of its line",
                       open + paragraphs(before) + "<a href=\"#x\">" + small + "</a> bbb ccc" + close + "<p>ddd</p>"});
      cases.push_back({std::string(tag) + " after " + count + " without it",
                       open + paragraphs(before) + "<b>bbb</b> ccc" + close + "<p>ddd</p>"});
    }
  }

  int index = 0;
  for (const Case& it : cases) {
    const auto epub = syntheticBook(work, index++, it.body, files);
    GfxRenderer renderer;
    Compared here;
    compare(epub, 0, renderer, here, it.name);
    if (HasFatalFailure()) break;
    EXPECT_GT(here.pages, 1) << it.name;
    EXPECT_EQ(here.pages, here.same) << here.differences;
  }
  std::error_code ignored;
  fs::remove_all(work, ignored);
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

// From a page that holds only a picture, laid out alone, to the text after it: laid out alone as well, or, where the
// two are in one paragraph, the page of the chapter's own that the reader goes to instead. The picture is on neither.
TEST(PagePreview, TurnsOnFromAPicturesPageToTheText) {
  struct Case {
    const char* name;
    std::string body;
    bool alone;
  };
  const std::string picture = "<img src=\"full.png\" alt=\"\"/>";
  const Case cases[] = {
      {"at the chapter's start, in a wrapper", "<div><p>" + picture + "</p><p>Text</p></div>", true},
      {"in mid-chapter, in a wrapper", "<div><p>aaa</p><p>" + picture + "</p><p>Text</p></div>", true},
      {"at the chapter's start, in the text's paragraph", "<p>" + picture + "Text</p>", false},
      {"in mid-chapter, in the text's paragraph", "<p>aaa</p><p>" + picture + "Text</p>", false},
  };
  const fs::path work = fs::temp_directory_path() / ("page_preview_picture_" + std::to_string(getpid()));
  fs::remove_all(work);
  fs::create_directories(work);
  const Section::BuildParams p = params(300, 240);
  GfxRenderer renderer;
  int book = 0;
  for (const Case& c : cases) {
    SCOPED_TRACE(c.name);
    const auto epub = syntheticBook(work, book++, c.body, {{"full.png", "image/png", syntheticPngHeader(300, 240)}});
    const std::string html = Section::sectionHtmlCachePath(epub->getCachePath(), 0);
    Section chapter(epub, 0, renderer);
    ASSERT_TRUE(chapter.createSectionFile(p, {}, /*skipEviction=*/true));
    ASSERT_TRUE(chapter.loadSectionFile(p));
    // The picture's page, and the text's right after it.
    ASSERT_GE(chapter.pageCount, 2);
    const uint16_t text = static_cast<uint16_t>(chapter.pageCount - 1);
    const uint16_t shown = static_cast<uint16_t>(text - 1);
    chapter.currentPage = shown;
    const auto shownPage = chapter.loadPageFromSectionFile();
    ASSERT_TRUE(shownPage);
    ASSERT_TRUE(shownPage->isImageOnly());
    PagePreview place;
    if (shown > 0) {
      PagePreviewFinder finder;
      ASSERT_TRUE(finder.begin(html, *chapter.getVisibleTextOffsetForPage(shown), PageStart(*shownPage).starts, nullptr,
                               shownPage->startsAtBreak));
      ASSERT_EQ(PagePreviewFinder::Step::Found, finder.step(0));
      place = finder.found();
    }
    {
      Section preview(epub, 0, renderer);
      preview.setPagePreview(&place);
      ASSERT_TRUE(preview.createSectionFile(p, {}, /*skipEviction=*/false));
    }
    ASSERT_EQ(place.offset, place.end);
    ASSERT_TRUE(place.endsAtText);

    PagePreviewFinder onward;
    ASSERT_TRUE(onward.begin(html, place.end, PagePreviewFinder::Starts::Text, &place, place.endsAtBreak));
    ASSERT_EQ(PagePreviewFinder::Step::Found, onward.step(0));
    PagePreview next = onward.found();
    ASSERT_EQ(place.end, next.offset);
    EXPECT_EQ(c.alone, LayoutPreviewPages::movesOn(place.offset, next.offset, next.pastPicture));
    if (c.alone) {
      Section preview(epub, 0, renderer);
      preview.setPagePreview(&next);
      ASSERT_TRUE(preview.createSectionFile(p, {}, /*skipEviction=*/false));
      const auto page = preview.loadPageFromSectionFile();
      ASSERT_TRUE(page);
      EXPECT_FALSE(page->hasImages());
      std::vector<std::string> words;
      addWords(*page, words);
      EXPECT_EQ("Text", joined(words));
    }

    // EpubReaderActivity::turnFromPreview without a page of its own to go to: the page of the text after the picture.
    EXPECT_EQ(text, EpubNavigationTarget::makeVisibleOffset(place.end).pageIn(chapter));
    chapter.currentPage = text;
    const auto textPage = chapter.loadPageFromSectionFile();
    ASSERT_TRUE(textPage);
    EXPECT_FALSE(textPage->hasImages());
  }
  fs::remove_all(work);
}

// The place of a page is looked for by the text before it. Two kinds of page cannot be told by that: one that starts
// with a picture after another picture, and one whose first line starts with a small picture inside a paragraph. The
// reader has no place for those, and never shows another page in their stead.
TEST(PagePreview, HasNoPlaceForAPageItWouldNotComeTo) {
  const fs::path work = fs::temp_directory_path() / ("page_preview_no_place_" + std::to_string(getpid()));
  fs::remove_all(work);
  fs::create_directories(work);
  const std::vector<SyntheticFile> files = {{"full.png", "image/png", syntheticPngHeader(300, 240)},
                                            {"half.png", "image/png", syntheticPngHeader(100, 96)},
                                            {"i.png", "image/png", syntheticPngHeader(20, 20)}};
  const auto picture = [](const char* const name) {
    return std::string("<p><img src=\"") + name + ".png\" alt=\"" + name + "\"/></p>";
  };
  const std::string small = "<img src=\"i.png\" alt=\"i\"/>";
  // A paragraph with a small picture before each of its words, which ends up at the start of a line, and of a page.
  std::string beforeEach = "<p>";
  // And one with it after each, which leaves it at the end of the line before the page's.
  std::string afterEach = "<p>";
  for (int i = 0; i < 40; ++i) {
    const std::string word = "wordwordword" + std::to_string(10 + i);
    beforeEach += small + "\u00a0" + word + " ";
    afterEach += word + "\u00a0" + small + " ";
  }
  beforeEach += "</p>";
  afterEach += "</p>";
  constexpr int kSome = -1;
  constexpr int kAny = -2;
  struct Case {
    const char* name;
    std::string body;
    int notFound;  // or kSome, kAny
  };
  const Case cases[] = {
      {"pictures alone", picture("full") + picture("full") + picture("full"), 2},
      {"pictures after text", "<p>aaa</p>" + picture("full") + picture("full") + "<p>bbb</p>", 1},
      {"a picture after one on the text's page", "<p>aaa</p>" + picture("half") + picture("full") + "<p>bbb</p>", 1},
      {"a picture after a rule on the text's page", "<p>aaa</p><hr/>" + picture("full") + "<p>bbb</p>", 1},
      {"one picture between texts", "<p>aaa</p>" + picture("full") + "<p>bbb</p>", 0},
      {"a small picture before each word", "<p>aaa</p>" + beforeEach, kSome},
      // The line can read from the right, so one that ends with a picture counts as one that starts with it.
      {"a small picture after each word", "<p>aaa</p>" + afterEach, kAny},
  };
  int index = 0;
  for (const Case& it : cases) {
    SCOPED_TRACE(it.name);
    const auto epub = syntheticBook(work, index++, it.body, files);
    GfxRenderer renderer;
    Compared here;
    compare(epub, 0, renderer, here, it.name);
    if (HasFatalFailure()) break;
    EXPECT_GT(here.pages, 1);
    if (it.notFound == kSome) EXPECT_GT(here.notFound, 0);
    if (it.notFound >= 0) EXPECT_EQ(it.notFound, here.notFound);
    EXPECT_EQ(here.pages, here.same + here.notFound) << here.differences;
  }
  std::error_code ignored;
  fs::remove_all(work, ignored);
}

// A page that starts with the line that names a picture is not turned on to by its text, which is after that line.
TEST(PagePreview, DoesNotTakeAPicturesAltTextForTheBooks) {
  const fs::path work = fs::temp_directory_path() / ("page_preview_alt_" + std::to_string(getpid()));
  fs::remove_all(work);
  fs::create_directories(work);
  const Section::BuildParams p = params(300, 240);
  GfxRenderer renderer;
  const std::string full = "<p><img src=\"full.png\" alt=\"\"/></p>";
  const auto endsAtText = [&](const int book, const std::string& body) {
    const auto epub = syntheticBook(work, book, body, {{"full.png", "image/png", syntheticPngHeader(300, 240)}});
    PagePreview place;
    Section preview(epub, 0, renderer);
    preview.setPagePreview(&place);
    EXPECT_TRUE(preview.createSectionFile(p, {}, /*skipEviction=*/false));
    EXPECT_EQ(0u, place.end);
    return place.endsAtText;
  };
  const std::string named = "<img src=\"missing.png\" alt=\"x\"/>";
  EXPECT_FALSE(endsAtText(0, full + "<p>" + named + "</p><p>bbb</p>"));
  // With the text in its own paragraph the page is looked for from there, the line with it.
  EXPECT_TRUE(endsAtText(1, full + "<p>" + named + "bbb</p>"));
  // An item's marker comes before the line, and is no text of the book's either.
  EXPECT_FALSE(endsAtText(2, full + "<ul><li><p>" + named + "</p></li><li>bbb</li></ul>"));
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

// Text after a block's end is a paragraph, without a tag that says so.
TEST(PagePreviewFinder, TellsAParagraphWithoutATagOfItsOwn) {
  const auto opens = [](const std::string& body) {
    const Place place = placeOf(document(body), 3);
    EXPECT_TRUE(place.found) << body;
    return place.preview.opensParagraph;
  };
  EXPECT_TRUE(opens("<div><p>One</p> two</div>"));
  EXPECT_TRUE(opens("<div><div>One</div>two</div>"));
  EXPECT_TRUE(opens("<div><p>One</p><hr/>two</div>"));
  EXPECT_TRUE(opens("<div><p>One</p><i>two</i></div>"));
  EXPECT_TRUE(opens("<div><p>One</p><a><b>two</b></a></div>"));
  EXPECT_FALSE(opens("<div><p>One</p><a><span></span><p>two</p></a></div>"));
  EXPECT_FALSE(opens("<div><p>One two</p></div>"));
  EXPECT_FALSE(opens("<p><i>One</i> two</p>"));
  EXPECT_FALSE(opens("<div><p>One</p><p>two</p></div>"));  // its tag is what the page starts at
  EXPECT_FALSE(opens("<p>One<span><br/></span>two</p>"));
}

// A small picture is in the line of the text after it. Where the page's first line has one before its words, and no tag
// opens the paragraph they are in, the page starts at the picture.
TEST(PagePreviewFinder, StartsAtTheSmallPictureALooseParagraphBeginsWith) {
  const auto place = [](const std::string& body, const PagePreviewFinder::Starts starts) {
    const Place found = placeOf(document(body), 3, starts);
    EXPECT_TRUE(found.found) << body;
    return found;
  };
  constexpr auto kPicture = PagePreviewFinder::Starts::LinePicture;
  const Place alone = place("<div><p>One</p><img src=\"a.png\"/> two</div>", kPicture);
  EXPECT_TRUE(begins(alone.rest, "<img src=\"a.png\"/> two")) << alone.rest;
  EXPECT_EQ("body div ", alone.open);
  EXPECT_TRUE(alone.preview.opensParagraph);
  EXPECT_FALSE(alone.preview.pastPicture);
  EXPECT_FALSE(alone.preview.afterLinePicture);
  // The first of several, and the element it is in.
  EXPECT_TRUE(begins(place("<p>One</p><img src=\"a.png\"/><img src=\"b.png\"/>two", kPicture).rest, "<img src=\"a"));
  const Place inside = place("<p>One</p><a><i><img src=\"a.png\"/></i></a> two", kPicture);
  EXPECT_TRUE(begins(inside.rest, "<a><i><img")) << inside.rest;
  EXPECT_TRUE(inside.preview.opensParagraph);
  // One of a paragraph before is past, and one in the middle of a paragraph has no place, as before.
  EXPECT_TRUE(begins(place("<p>One</p><img src=\"a.png\"/><p></p>two", kPicture).rest, "two"));
  EXPECT_TRUE(begins(place("<p>One</p><img src=\"a.png\"/><p>two</p>", kPicture).rest, "<p>two"));
  EXPECT_TRUE(place("<p>One<img src=\"a.png\"/>two</p>", kPicture).preview.afterLinePicture);
  // Without one in its first line the page starts after the picture, which is a block on a page before.
  const Place past = place("<div><p>One</p><img src=\"a.png\"/> two</div>", PagePreviewFinder::Starts::Text);
  EXPECT_TRUE(begins(past.rest, "two")) << past.rest;
  EXPECT_TRUE(past.preview.pastPicture);
  EXPECT_TRUE(past.preview.opensParagraph);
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

// Where the book itself ended the page before, the blank lines above the text are on this one: from the first <br> on,
// which leaves none where it ends the line of the text before.
TEST(PagePreviewFinder, TakesTheBlankLinesAfterABreakOfTheBooksOwn) {
  const auto atBreak = [](const std::string& body) {
    return placeOf(document(body), 3, PagePreviewFinder::Starts::Text, nullptr, /*atBreak=*/true);
  };
  const Place inLine = atBreak("<p>One<a id=\"x\"></a><br/><br/><b>two</b></p>");
  EXPECT_TRUE(begins(inLine.rest, "<br/><br/><b>two"));
  EXPECT_TRUE(inLine.preview.startsAtBreak);
  EXPECT_TRUE(inLine.preview.atLineEnd);
  const Place between = atBreak("<p>One</p><br/><br/><p>two</p>");
  EXPECT_TRUE(begins(between.rest, "<br/><br/><p>two"));
  EXPECT_FALSE(between.preview.atLineEnd);
  // The first ended the line, inside an element that is over.
  const Place inner = atBreak("<p>One<i><br/></i><br/>two</p>");
  EXPECT_TRUE(begins(inner.rest, "<br/>two"));
  EXPECT_FALSE(inner.preview.atLineEnd);
  const Place block = atBreak("<p>One</p><p><br/>two</p>");
  EXPECT_TRUE(begins(block.rest, "<p><br/>two"));
  EXPECT_FALSE(block.preview.atLineEnd);
  // A picture has content on its line, as text has; a rule is a block.
  const Place picture = atBreak("<p>One</p><p><img src=\"a.png\"/><br/><br/>two</p>");
  EXPECT_TRUE(begins(picture.rest, "<br/><br/>two")) << picture.rest;
  EXPECT_TRUE(picture.preview.atLineEnd);
  const Place rule = atBreak("<div>One<hr/><br/><br/>two</div>");
  EXPECT_TRUE(begins(rule.rest, "<br/><br/>two")) << rule.rest;
  EXPECT_FALSE(rule.preview.atLineEnd);
  // A page the text before had filled: the last one, as ever.
  EXPECT_TRUE(begins(placeOf(document("<p>One<br/><br/>two</p>"), 3).rest, "<br/>two"));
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

// A page that holds a picture alone has no text: the page after it starts at the same offset, and must not start with
// the wrapper that opened at that offset too and holds both.
TEST(PagePreviewFinder, ReadsOnFromAPictureAtTheChaptersStart) {
  const PagePreview start;
  const Place text = placeOf(document("<div><p><img src=\"a.png\"/></p><p>Text</p></div>"), 0,
                             PagePreviewFinder::Starts::Text, &start);
  ASSERT_TRUE(text.found);
  EXPECT_TRUE(begins(text.rest, "<p>Text")) << text.rest;
  EXPECT_EQ("body div ", text.open);
  EXPECT_EQ(0u, text.preview.offset);
  EXPECT_TRUE(text.preview.pastPicture);
  const Place bare =
      placeOf(document("<p><img src=\"a.png\"/></p><p>Text</p>"), 0, PagePreviewFinder::Starts::Text, &start);
  EXPECT_TRUE(begins(bare.rest, "<p>Text")) << bare.rest;
  EXPECT_EQ("body ", bare.open);
}

TEST(PagePreviewFinder, ReadsOnFromAPictureInsideTheElementsAroundIt) {
  const std::string html = document("<div><p>aaa</p><p><img src=\"a.png\"/></p><p>bbb</p></div>");
  EXPECT_TRUE(begins(placeOf(html, 3, PagePreviewFinder::Starts::Other).rest, "<p><img"));
  const Place text = afterThePicture(html, 3);
  EXPECT_TRUE(begins(text.rest, "<p>bbb")) << text.rest;
  EXPECT_EQ("body div ", text.open);
  EXPECT_TRUE(text.preview.pastPicture);
}

// The page before has text and then the picture, or the picture alone: the wrapper opened there either way.
TEST(PagePreviewFinder, LeavesAPictureBeforeTheTextOnThePageBefore) {
  const Place one = afterThePicture(document("<p>aaa</p><div><p><img src=\"a.png\"/></p><p>bbb</p></div>"), 3);
  EXPECT_TRUE(begins(one.rest, "<p>bbb")) << one.rest;
  EXPECT_EQ("body div ", one.open);
  const Place two = afterThePicture(
      document("<p>aaa</p><div><p><img src=\"a.png\"/></p><p><img src=\"b.png\"/></p><p>bbb</p></div>"), 3);
  EXPECT_TRUE(begins(two.rest, "<p>bbb")) << two.rest;
  EXPECT_EQ("body div ", two.open);
  // A <br> of a block before the picture is before it too.
  const Place spaced = afterThePicture(document("<p>aaa</p><br/><p><img src=\"a.png\"/></p><p>bbb</p>"), 3);
  EXPECT_TRUE(begins(spaced.rest, "<p>bbb")) << spaced.rest;
  // In an item whose text began on a page before, so its marker is there too.
  const Place item = afterThePicture(document("<ul><li><p>aaa</p><p><img src=\"a.png\"/></p><p>bbb</p></li></ul>"), 3);
  EXPECT_TRUE(begins(item.rest, "<p>bbb")) << item.rest;
  EXPECT_EQ("body ul li ", item.open);
  EXPECT_TRUE(item.preview.pastPicture);
}

// The marker of an item is a line of text at the picture's offset, so a page of text can start with it. The names do
// not tell whether one does, and an item shown twice is better than one left out. Read on from a page before, the text
// itself starts the page (PagePreview::endsAtText), and the item with its picture is behind it.
TEST(PagePreviewFinder, KeepsAPictureWithTheItemItStarts) {
  constexpr auto kText = PagePreviewFinder::Starts::Text;
  const auto startsAt = [&](const std::string& body, const char* at, const char* open, const char* textAt,
                            const char* textOpen) {
    SCOPED_TRACE(body);
    const std::string html = document(body);
    const Place item = placeOf(html, 3);
    ASSERT_TRUE(item.found);
    EXPECT_TRUE(begins(item.rest, at)) << item.rest;
    EXPECT_EQ(open, item.open);
    EXPECT_FALSE(item.preview.pastPicture);
    const PagePreview start;
    const Place picture = placeOf(html, 3, PagePreviewFinder::Starts::Other);
    for (const PagePreview* from : {&start, &picture.preview, &item.preview}) {
      const Place text = placeOf(html, 3, kText, from);
      ASSERT_TRUE(text.found);
      EXPECT_TRUE(begins(text.rest, textAt)) << text.rest;
      EXPECT_EQ(textOpen, text.open);
      EXPECT_TRUE(text.preview.pastPicture);
    }
  };
  startsAt("<p>aaa</p><ul><li><p><img src=\"a.png\"/></p></li><li>bbb</li></ul>", "<ul><li><p><img", "body ", "<li>bbb",
           "body ul ");
  startsAt("<ol><li>aaa</li><li><p><img src=\"a.png\"/></p></li><li>b</li></ol>", "<li><p><img", "body ol ", "<li>b<",
           "body ol ");
  startsAt("<p>aaa</p><ul><li><p><img src=\"a.png\"/></p><p>bbb</p></li></ul>", "<ul><li><p><img", "body ", "<p>bbb",
           "body ul li ");
  startsAt("<p>aaa</p><ul><li><img src=\"a.png\"/></li></ul><p>bbb</p>", "<ul><li><img", "body ", "<p>bbb", "body ");
  startsAt("<p>aaa</p><ul><li><hr/></li><li>bbb</li></ul>", "<ul><li><hr", "body ", "<li>bbb", "body ul ");

  // The items before it have been counted.
  const std::string numbered = document("<ol><li>aaa</li><li><img src=\"a.png\"/></li><li>b</li></ol>");
  const Place second = placeOf(numbered, 3);
  EXPECT_EQ(1, second.preview.tags[1].items);
  EXPECT_EQ(2, placeOf(numbered, 3, kText, &second.preview).preview.tags[1].items);

  // A picture before the list is on a page before.
  const std::string both =
      document("<p>aaa</p><p><img src=\"a.png\"/></p><ul><li><img src=\"b.png\"/></li><li>bbb</li></ul>");
  const Place list = placeOf(both, 3);
  EXPECT_TRUE(begins(list.rest, "<ul><li><img src=\"b.png\"")) << list.rest;
  EXPECT_TRUE(list.preview.pastPicture);
  const Place text = placeOf(both, 3, kText, &list.preview);
  EXPECT_TRUE(begins(text.rest, "<li>bbb")) << text.rest;
  EXPECT_TRUE(text.preview.pastPicture);
}

// The start of the next block, or a line break, ends the picture's paragraph as its own end does.
TEST(PagePreviewFinder, LeavesAPictureBeforeItsCaptionOnThePageBefore) {
  const Place caption =
      afterThePicture(document("<p>aaa</p><figure><img src=\"a.png\"/><figcaption>bbb</figcaption></figure>"), 3);
  EXPECT_TRUE(begins(caption.rest, "<figcaption>bbb")) << caption.rest;
  EXPECT_EQ("body figure ", caption.open);
  const Place line = afterThePicture(document("<p>aaa</p><p><img src=\"a.png\"/><br/>bbb</p>"), 3);
  EXPECT_TRUE(begins(line.rest, "<br/>bbb")) << line.rest;
  EXPECT_EQ("body p ", line.open);
  EXPECT_TRUE(line.preview.pastPicture);
}

TEST(PagePreviewFinder, LeavesAFloatedFigureOrARuleOnThePageBefore) {
  const std::string figure = "<div class=\"figleft\"><img src=\"a.png\"/></div><p>bbb</p>";
  const Place bare = afterThePicture(document("<p>aaa</p>" + figure), 3);
  EXPECT_TRUE(begins(bare.rest, "<p>bbb")) << bare.rest;
  const Place wrapped = afterThePicture(document("<p>aaa</p><div>" + figure + "</div>"), 3);
  EXPECT_TRUE(begins(wrapped.rest, "<p>bbb")) << wrapped.rest;
  EXPECT_EQ("body div ", wrapped.open);
  const Place rule = afterThePicture(document("<p>aaa</p><div><hr/><p>bbb</p></div>"), 3);
  EXPECT_TRUE(begins(rule.rest, "<p>bbb")) << rule.rest;
  EXPECT_EQ("body div ", rule.open);
  EXPECT_TRUE(rule.preview.pastPicture);
}

// A drop cap is a picture too. The names do not tell it from a page's picture with its text in the same paragraph,
// which the reader does not turn on to alone (LayoutPreviewPages::movesOn).
TEST(PagePreviewFinder, KeepsAPictureWithTheTextOfItsParagraph) {
  const std::string cap = "<p>aaa</p><p><span><img src=\"T.png\"/></span>bbb</p>";
  EXPECT_TRUE(begins(placeOf(document(cap), 3).rest, "<p><span><img"));
  EXPECT_EQ("body ", placeOf(document(cap), 3).open);
  EXPECT_FALSE(placeOf(document(cap), 3).preview.pastPicture);
  const Place wrapped = placeOf(document("<div><p>aaa</p><p><span><img src=\"T.png\"/></span>bbb</p></div>"), 3);
  EXPECT_TRUE(begins(wrapped.rest, "<p><span><img")) << wrapped.rest;
  EXPECT_EQ("body div ", wrapped.open);

  const Place paragraph = afterThePicture(document("<p>aaa</p><p><img src=\"a.png\"/>bbb</p>"), 3);
  EXPECT_TRUE(begins(paragraph.rest, "<p><img")) << paragraph.rest;
  EXPECT_FALSE(paragraph.preview.pastPicture);
  const PagePreview start;
  const Place first = placeOf(document("<p><img src=\"a.png\"/>Text</p>"), 0, PagePreviewFinder::Starts::Text, &start);
  EXPECT_TRUE(begins(first.rest, "<p><img")) << first.rest;
  EXPECT_FALSE(first.preview.pastPicture);
}

// One between the words of a paragraph: its place is its own tag, and the text goes on after it.
TEST(PagePreviewFinder, ReadsOnFromAPictureInsideAParagraphsText) {
  const std::string html = document("<p>aaa <img src=\"a.png\"/> bbb</p>");
  EXPECT_TRUE(begins(placeOf(html, 3, PagePreviewFinder::Starts::Other).rest, "<img"));
  const Place text = afterThePicture(html, 3);
  EXPECT_TRUE(begins(text.rest, "bbb</p>")) << text.rest;
  EXPECT_EQ("body p ", text.open);
  EXPECT_TRUE(text.preview.pastPicture);
  EXPECT_TRUE(text.preview.afterLinePicture);
  // Not one of a paragraph before, nor one the page starts with.
  const auto afterLine = [](const char* const body) { return placeOf(document(body), 3).preview.afterLinePicture; };
  EXPECT_FALSE(afterLine("<p>aaa <img src=\"a.png\"/></p><p>bbb</p>"));
  EXPECT_FALSE(afterLine("<p>aaa</p><p><img src=\"a.png\"/></p><p>bbb</p>"));
  EXPECT_FALSE(afterLine("<p>aaa</p><p><img src=\"a.png\"/>bbb</p>"));
  EXPECT_FALSE(afterLine("<p>aaa <img src=\"a.png\"/><br/>bbb</p>"));
  EXPECT_TRUE(afterLine("<p>aaa <img src=\"a.png\"/> <i>bbb</i></p>"));
}

// A row set as paragraphs can have its pictures below its text: they are past once the table is.
TEST(PagePreviewFinder, KeepsARowsPictureUntilTheTableEnds) {
  const std::string row = document("<p>aaa</p><table><tr><td><img src=\"a.png\"/></td><td>bbb</td></tr></table>");
  EXPECT_TRUE(begins(placeOf(row, 3).rest, "<table><tr><td><img"));
  EXPECT_TRUE(begins(placeOf(row, 3, PagePreviewFinder::Starts::Table).rest, "<table><tr><td><img"));
  const Place text = afterThePicture(
      document("<p>aaa</p><div><table><tr><td><img src=\"a.png\"/></td></tr></table><p>bbb</p></div>"), 3);
  EXPECT_TRUE(begins(text.rest, "<p>bbb")) << text.rest;
  EXPECT_EQ("body div ", text.open);
}

TEST(PagePreviewFinder, FailsPastTheEndAndOnWhatDoesNotParse) {
  EXPECT_FALSE(placeOf("<html><body><p>One</p></body></html>", 3).found);
  EXPECT_FALSE(placeOf("<html><body><p>One<!-- </p><p>two</p></body></html>", 4).found);
  EXPECT_TRUE(placeOf("<html><body><p>One</i></p><p>two</p></body></html>", 4).found)
      << "read past, as the layout does";
  PagePreviewFinder finder;
  EXPECT_FALSE(finder.begin("/nothing/here.xhtml", 3, PagePreviewFinder::Starts::Text));
}

// What is open at the page is read again from its start tags' places in the source: not where the source has no such
// tag there, or one that is not read the same way alone.
TEST(PagePreviewFinder, FailsWhereAnErrorsRepairNeedsWhatCameBefore) {
  const std::string good = "<html><body><p>One</p><p>two</p></body></html>";
  EXPECT_TRUE(placeOf(good, 4).found);
  for (const std::string& broken :
       {std::string("<h1></h1><p>One</p><p>two</p>"),  // the <body> is not in the source
        std::string("<html><body><p class='a>One</p><p class='b'>two</p></body></html>"),  // the text was the value's
        std::string("<html><body class=a'b><p>One</p><p>two</p></body></html>"),
        std::string("<html><body></i><p>One<p>two</body></html>")}) {
    EXPECT_FALSE(placeOf(broken, 4).found) << broken;
  }
}

TEST(PagePreviewFinder, ReadsALongChapterInSteps) {
  std::string html = "<html><body>";
  for (int i = 0; i < 4000; ++i) html += "<p>word word word</p>";
  html += "<p>last</p></body></html>";
  const fs::path file = fs::temp_directory_path() / ("page_preview_steps_" + std::to_string(getpid()) + ".xhtml");
  std::ofstream(file, std::ios::binary) << html;
  const host_clock::Ticking ticking;
  int steps = 1;
  {
    PagePreviewFinder finder;  // closes the file, which Windows does not delete open
    ASSERT_TRUE(finder.begin(file.string(), 48000, PagePreviewFinder::Starts::Text));
    while (finder.step(1) == PagePreviewFinder::Step::More) ++steps;
    EXPECT_EQ(html.find("<p>last"), finder.found().begin);
  }
  fs::remove(file);
  EXPECT_GT(steps, 1);
}
