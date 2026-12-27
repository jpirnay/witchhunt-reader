// The printed pages of a book that is one file, each named by the book's page list: 1,000 of them in one chapter. The
// list, the labels found and those of the open chapter stay on the card. What the reader sees must be what the same
// book shows with its pages marked in the text, and "Go to printed page" must lead to the page that shows the number.
#include <Arduino.h>  // host_clock
#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "Epub.h"
#include "Epub/Page.h"
#include "Epub/Section.h"
#include "Epub/parsers/ChapterPageList.h"
#include "Epub/parsers/PageListSink.h"
#include "GfxRenderer.h"
#include "HalStorage.h"
#include "SyntheticBook.h"

namespace fs = std::filesystem;

namespace {

constexpr int kPrinted = 1000;
constexpr int kStandsTwice = 7;
constexpr int kItsSecondPlace = 900;

// The number on printed page `i`. One stands twice, as in a book that starts to count anew.
std::string labelOf(const int i) { return std::to_string(i == kItsSecondPlace ? kStandsTwice : i); }
std::string idOf(const int i) { return "p" + std::to_string(i); }

// Two one-line paragraphs a page, so two numbers.
Section::BuildParams shortPages() {
  Section::BuildParams p;
  p.fontId = 0;
  p.lineCompression = TextScale();
  p.viewportWidth = 480;
  p.viewportHeight = 48;
  p.fontSizeNormalization = false;
  p.embeddedStyle = false;
  return p;
}

// One short word a line and a few lines a page, so a few steps of filler put any two words on two pages.
Section::BuildParams narrowPages(const int width) {
  Section::BuildParams p = shortPages();
  p.viewportWidth = width;
  p.viewportHeight = 100;
  return p;
}

// None: elements that only the book's list calls a page, and whose title is no number.
enum class Marks { None, Unnamed, Named };

std::string bodyOf(const Marks marks) {
  std::string body;
  for (int i = 1; i <= kPrinted; ++i) {
    body += "<p><span id=\"" + idOf(i) + "\"";
    if (marks == Marks::None) body += " title=\"A place\"";
    if (marks != Marks::None) body += " epub:type=\"pagebreak\"";
    if (marks == Marks::Named) body += " title=\"" + labelOf(i) + "\"";
    body += "></span>word</p>\n";
  }
  return body;
}

struct Entry {
  std::string href;
  std::string id;
  std::string label;
};

std::vector<Entry> listOf(const std::string& href) {
  std::vector<Entry> list;
  for (int i = 1; i <= kPrinted; ++i) list.push_back({href, idOf(i), labelOf(i)});
  return list;
}

void writeList(const std::string& cachePath, const std::vector<Entry>& list) {
  PageListSink sink(cachePath);
  for (const Entry& e : list) sink.addEntry(e.href, e.id, e.label);
  sink.finalize();
}

class PrintedPagesTest : public testing::Test {
 protected:
  fs::path work;
  GfxRenderer renderer;

  void SetUp() override {
    work = fs::temp_directory_path() / ("printed_pages_" + std::to_string(static_cast<long>(getpid()))) /
           testing::UnitTest::GetInstance()->current_test_info()->name();
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override {
    std::error_code ec;  // Windows keeps a file that is still open
    fs::remove_all(work, ec);
  }

  // The first page that holds `word`, also as a part of one, -1 if none does.
  static int pageOfWord(Section& section, const std::string_view word) {
    for (int at = 0; at < section.pageCount; ++at) {
      section.currentPage = at;
      const auto page = section.loadPageFromSectionFile();
      if (!page) continue;
      for (const auto& element : page->elements) {
        const auto holds = [word](const TextBlock& block) {
          for (uint16_t w = 0; w < block.wordCount(); ++w) {
            if (std::string_view(block.wordText(w), block.wordTextLen(w)).find(word) != std::string_view::npos) {
              return true;
            }
          }
          return false;
        };
        if (element->getTag() == TAG_PageLine) {
          const TextBlock* const block = static_cast<const PageLine&>(*element).getBlock();
          if (block && block->valid() && holds(*block)) return at;
        } else if (element->getTag() == TAG_PageTable) {
          for (const auto& row : static_cast<const PageTableFragment&>(*element).getRows()) {
            for (const auto& cell : row.cells) {
              for (const auto& line : cell.lines) {
                if (holds(*line)) return at;
              }
            }
          }
        }
      }
    }
    return -1;
  }

  // The first page with a picture, of its own or in a table's cell.
  static int pageOfPicture(Section& section) {
    for (int at = 0; at < section.pageCount; ++at) {
      section.currentPage = at;
      const auto page = section.loadPageFromSectionFile();
      if (!page) continue;
      for (const auto& element : page->elements) {
        if (element->getTag() == TAG_PageImage) return at;
        if (element->getTag() != TAG_PageTable) continue;
        for (const auto& row : static_cast<const PageTableFragment&>(*element).getRows()) {
          for (const auto& cell : row.cells) {
            if (!cell.images.empty()) return at;
          }
        }
      }
    }
    return -1;
  }

  // What the status bar says on each page: the labels on it, else the nearest one before.
  std::vector<std::string> bars(const std::shared_ptr<Epub>& epub) {
    Section section(epub, 0, renderer);
    EXPECT_TRUE(section.createSectionFile(shortPages(), {}, /*skipEviction=*/true));
    EXPECT_TRUE(section.loadSectionFile(shortPages()));
    EXPECT_FALSE(section.isSimplified());
    std::vector<std::string> out;
    for (int page = 0; page < section.pageCount; ++page) {
      const auto onPage = section.getPrintedPageLabelForPage(static_cast<uint16_t>(page));
      out.push_back(onPage ? *onPage
                           : section.getNearestPrintedPageLabelAtOrBefore(static_cast<uint16_t>(page)).value_or("-"));
    }
    return out;
  }
};

}  // namespace

TEST_F(PrintedPagesTest, AListGivesTheLabelsThatMarksInTheTextGive) {
  const auto marked = bars(syntheticBook(work, 0, bodyOf(Marks::Named)));
  ASSERT_EQ(marked.size(), static_cast<size_t>(kPrinted / 2));
  EXPECT_EQ(marked.front(), "(1/2)");
  EXPECT_EQ(marked.back(), "(999/1000)");

  const auto inOrder = syntheticBook(work, 1, bodyOf(Marks::None));
  writeList(inOrder->getCachePath(), listOf(inOrder->getSpineItem(0).href));
  EXPECT_EQ(bars(inOrder), marked);

  // Its order is the book's as a rule. Backwards is the worst it can be.
  const auto backwards = syntheticBook(work, 2, bodyOf(Marks::None));
  auto list = listOf(backwards->getSpineItem(0).href);
  std::reverse(list.begin(), list.end());
  writeList(backwards->getCachePath(), list);
  EXPECT_EQ(bars(backwards), marked);

  // Marks that say they are one, and leave the number to the list.
  const auto unnamed = syntheticBook(work, 3, bodyOf(Marks::Unnamed));
  writeList(unnamed->getCachePath(), listOf(unnamed->getSpineItem(0).href));
  EXPECT_EQ(bars(unnamed), marked);
}

// The attributes hold lists of words, and a name of blanks is none.
TEST_F(PrintedPagesTest, AMarkIsKnownByAWordOfItsAttributeAndABlankNameIsNone) {
  const auto epub = syntheticBook(
      work, 0,
      "<p><span id=\"a\" epub:type=\"pagebreak bodymatter\" title=\"1\"></span>one</p><p>two</p>"
      "<p><span id=\"b\" role=\"doc-pagebreak  none\" aria-label=\" \" title=\"2\"></span>three</p><p>four</p>"
      "<p><span id=\"c\" epub:type=\"pagebreak\" title=\" \"></span>five</p><p>six</p>"
      "<p><span id=\"d\" epub:type=\"pagebreaks\" title=\"4\"></span>seven</p>");
  writeList(epub->getCachePath(), {{epub->getSpineItem(0).href, "c", "3"}});
  EXPECT_EQ(bars(epub), (std::vector<std::string>{"(1)", "(2)", "(3)", "3"}));
}

TEST_F(PrintedPagesTest, APrintedPageAskedForIsThePageThatShowsIt) {
  const auto epub = syntheticBook(work, 0, bodyOf(Marks::None));
  writeList(epub->getCachePath(), listOf(epub->getSpineItem(0).href));
  Section section(epub, 0, renderer);
  ASSERT_TRUE(section.createSectionFile(shortPages(), {}, /*skipEviction=*/true));

  int lowest = 0;
  int highest = 0;
  ASSERT_TRUE(epub->getPrintedPageLabelRange(lowest, highest));
  EXPECT_EQ(lowest, 1);
  EXPECT_EQ(highest, kPrinted);
  const auto pageOf = [&](const int label) -> std::optional<uint16_t> {
    const auto entry = epub->findPrintedPageByLabel(label);
    return entry ? section.getPageForAnchor(entry->anchor) : std::nullopt;
  };
  for (const auto& [label, bar] : {std::pair<int, const char*>{1, "(1/2)"}, {kPrinted, "(999/1000)"}}) {
    const auto page = pageOf(label);
    ASSERT_TRUE(page.has_value()) << label;
    EXPECT_EQ(section.getPrintedPageLabelForPage(*page).value_or("none"), bar);
  }
  // The first of the two places, and the bar names the number at both.
  EXPECT_EQ(epub->findPrintedPageByLabel(kStandsTwice)->anchor, idOf(kStandsTwice));
  EXPECT_EQ(section.getPrintedPageLabelForPage(*pageOf(kStandsTwice)).value_or("none"), "(7/8)");
  const auto second = section.getPageForAnchor(idOf(kItsSecondPlace));
  ASSERT_TRUE(second.has_value());
  EXPECT_EQ(section.getPrintedPageLabelForPage(*second).value_or("none"), "(899/7)");
  EXPECT_EQ(section.getNearestPrintedPageLabelAtOrBefore(*second).value_or("none"), "7");
  EXPECT_FALSE(epub->findPrintedPageByLabel(kItsSecondPlace).has_value());
}

// A printed page starts with what follows its mark. Where that began a page of the reader, the number stood on the page
// before, and the jump to it landed there.
TEST_F(PrintedPagesTest, ANumberIsOnThePageOfWhatFollowsItsMark) {
  // "#" is the mark, "~" filler that moves the place down the page, word by word or paragraph by paragraph.
  const struct {
    const char* what;
    const char* body;
    bool paragraphs;
  } kPlaces[] = {
      {"before a paragraph's first word", "~<p>BEFORE</p><p><span #></span>NEXT</p>", true},
      {"a block of its own", "~<p>BEFORE</p><div #></div><p>NEXT</p>", true},
      {"after a paragraph's last word", "~<p>BEFORE <span #></span></p><p>NEXT</p>", true},
      {"between two paragraphs", "~<p>BEFORE</p><span #></span><p>NEXT</p>", true},
      {"on the paragraph", "~<p>BEFORE</p><p #>NEXT</p>", true},
      {"on a section with a heading", "~<p>BEFORE</p><section #><h2>NEXT</h2></section>", true},
      {"in the middle of a paragraph", "<p>~ BEFORE <span #></span>NEXT ~</p>", false},
      {"in a cell", "~<table><tr><td>BEFORE</td></tr><tr><td><span #></span>NEXT</td></tr></table>", true},
      {"on a row", "~<table><tr><td>BEFORE</td></tr><tr #><td>NEXT</td></tr></table>", true},
      {"after a table", "~<table><tr><td>BEFORE</td></tr></table><div #></div><p>NEXT</p>", true},
      {"after a cell's last word", "~<table><tr><td>BEFORE<span #></span></td></tr><tr><td>NEXT</td></tr></table>",
       true},
      {"glued to a paragraph's last word", "~<p>BEFORE<span #></span></p><p>NEXT</p>", true},
      {"glued to the word before it", "<p>~ BEFORE<span #></span> NEXT ~</p>", false},
      {"in loose text behind a block", "~<div><p>one two BEFORE</p><span #></span>NEXT and more</div><p>END</p>", true},
      {"with its number in the text", "~<p>BEFORE</p><p><span #>42</span>NEXT</p>", true},
      {"a hidden block with its number",
       "~<div><p>one two BEFORE</p><div # hidden=\"hidden\">42</div>NEXT and more</div>", true},
      {"hidden, in the middle of a paragraph", "<p>~ BEFORE <span # style=\"display:none\">42</span>NEXT ~</p>", false},
  };
  const auto filled = [](std::string body, const std::string& mark, const std::string& filler, const int count) {
    std::string fill;
    for (int i = 0; i < count; ++i) fill += filler;
    std::string out;
    for (const char c : body) out += c == '#' ? mark : c == '~' ? fill : std::string(1, c);
    return out;
  };
  const auto params = narrowPages(96);
  int index = 0;
  for (const auto& place : kPlaces) {
    // Whether the two words are on two pages behind `n` steps of filler.
    const auto check = [&](const bool listed, const int n) {
      SCOPED_TRACE(std::string(place.what) + (listed ? ", from the list, " : ", ") + std::to_string(n));
      const std::string mark = listed ? "id=\"p42\"" : "epub:type=\"pagebreak\" id=\"p42\" title=\"42\"";
      const auto epub =
          syntheticBook(work, index++, filled(place.body, mark, place.paragraphs ? "<p>filler</p>" : "filler ", n));
      if (listed) writeList(epub->getCachePath(), {{epub->getSpineItem(0).href, "p42", "42"}});
      Section section(epub, 0, renderer);
      EXPECT_TRUE(section.createSectionFile(params, {}, /*skipEviction=*/true));
      EXPECT_TRUE(section.loadSectionFile(params));
      const int before = pageOfWord(section, "BEFORE");
      const int next = pageOfWord(section, "NEXT");
      EXPECT_GE(before, 0);
      EXPECT_GE(next, before);
      EXPECT_EQ(section.getPageForAnchor("p42").value_or(9999), next);
      for (int page = 0; page < section.pageCount; ++page) {
        EXPECT_EQ(section.getPrintedPageLabelForPage(page).value_or("none"), page == next ? "(42)" : "none") << page;
      }
      return next > before;
    };
    int apart = -1;
    for (int n = 0; n < 6; ++n) {
      if (check(/*listed=*/false, n)) apart = n;
    }
    EXPECT_GE(apart, 0) << place.what << ": the filler never put the two words on two pages";
    check(/*listed=*/true, std::max(apart, 0));
  }
}

// Text without spaces is one word to the parser up to 32 characters.
TEST_F(PrintedPagesTest, ANumberInTextWithoutSpacesIsOnThePageOfTheCharacterAfterIt) {
  const auto params = narrowPages(100);
  bool apart = false;
  for (int n = 0; n < 24; ++n) {
    SCOPED_TRACE(n);
    std::string fill;
    for (int i = 0; i < 40 + n; ++i) fill += "\xe6\xbc\xa2";  // 漢
    const auto epub = syntheticBook(
        work, n,
        "<p>" + fill + "\xe5\x89\x8d<span epub:type=\"pagebreak\" id=\"p42\" title=\"42\"></span>\xe5\xbe\x8c" + fill +
            "</p>");
    Section section(epub, 0, renderer);
    ASSERT_TRUE(section.createSectionFile(params, {}, /*skipEviction=*/true));
    ASSERT_TRUE(section.loadSectionFile(params));
    const int next = pageOfWord(section, "\xe5\xbe\x8c");         // 後
    apart = apart || next > pageOfWord(section, "\xe5\x89\x8d");  // 前
    EXPECT_EQ(section.getPageForAnchor("p42").value_or(9999), next);
    EXPECT_EQ(section.getPrintedPageLabelForPage(next).value_or("none"), "(42)");
  }
  EXPECT_TRUE(apart);
}

// A picture has no text, so neither its page nor the text after it says which of the two a mark beside it is for.
TEST_F(PrintedPagesTest, ANumberBesideAPictureIsOnThePageOfWhatFollows) {
  const struct {
    const char* what;
    const char* body;
    bool ofPicture;
  } kPlaces[] = {
      {"before it", "~<p>BEFORE</p><p><span #></span><img src=\"pic.png\" alt=\"\"/></p><p>NEXT</p>", true},
      {"before it, in a block of its own",
       "~<p>BEFORE</p><div #></div><div><img src=\"pic.png\" alt=\"\"/></div><p>NEXT</p>", true},
      {"before it and its caption", "~<p>BEFORE</p><p><span #></span><img src=\"pic.png\" alt=\"\"/><br/>NEXT</p>",
       true},
      {"in its row",
       "~<table><tr><td>BEFORE</td><td>x</td></tr><tr><td><span #></span><img src=\"pic.png\" alt=\"\"/>"
       "</td><td></td></tr></table><p>NEXT</p>",
       true},
      {"behind it", "~<p>BEFORE</p><p><img src=\"pic.png\" alt=\"\"/><span #></span></p><p>NEXT</p>", false},
      {"behind its paragraph", "~<p>BEFORE</p><p><img src=\"pic.png\" alt=\"\"/></p><div #></div><p>NEXT</p>", false},
  };
  auto params = shortPages();
  params.viewportHeight = 160;
  int index = 0;
  for (const auto& place : kPlaces) {
    for (const uint32_t height : {60u, 150u}) {
      SCOPED_TRACE(std::string(place.what) + ", " + std::to_string(height) + " high");
      bool apart = false;
      for (int n = 0; n < 7; ++n) {
        SCOPED_TRACE(n);
        std::string body;
        for (const char c : std::string(place.body)) {
          if (c == '#') {
            body += "epub:type=\"pagebreak\" id=\"p42\" title=\"42\"";
          } else if (c == '~') {
            for (int i = 0; i < n; ++i) body += "<p>filler</p>";
          } else {
            body += c;
          }
        }
        const auto epub =
            syntheticBook(work, index++, body, {{"pic.png", "image/png", syntheticPngHeader(100, height)}});
        Section section(epub, 0, renderer);
        ASSERT_TRUE(section.createSectionFile(params, {}, /*skipEviction=*/true));
        ASSERT_TRUE(section.loadSectionFile(params));
        const int picture = pageOfPicture(section);
        const int next = pageOfWord(section, "NEXT");
        ASSERT_GE(picture, 0);
        ASSERT_GE(next, picture);
        apart = apart || next > picture;
        EXPECT_EQ(section.getPageForAnchor("p42").value_or(9999), place.ofPicture ? picture : next);
        EXPECT_EQ(section.getPrintedPageLabelForPage(place.ofPicture ? picture : next).value_or("none"), "(42)");
      }
      EXPECT_TRUE(apart) << "the picture and the text after it were always on one page";
    }
  }
}

// A scanned book: a picture a page, and no text at all.
TEST_F(PrintedPagesTest, EachPictureOfAScannedBookHasItsOwnNumber) {
  auto params = shortPages();
  params.viewportHeight = 160;
  std::string body;
  for (int i = 1; i <= 40; ++i) {
    body += "<div><span id=\"" + idOf(i) + "\"></span><img src=\"pic.png\" alt=\"\"/></div>\n";
  }
  const auto epub = syntheticBook(work, 0, body, {{"pic.png", "image/png", syntheticPngHeader(100, 150)}});
  std::vector<Entry> list;
  for (int i = 1; i <= 40; ++i) list.push_back({epub->getSpineItem(0).href, idOf(i), labelOf(i)});
  writeList(epub->getCachePath(), list);
  Section section(epub, 0, renderer);
  ASSERT_TRUE(section.createSectionFile(params, {}, /*skipEviction=*/true));
  ASSERT_TRUE(section.loadSectionFile(params));
  ASSERT_EQ(section.pageCount, 40);
  for (int i = 1; i <= 40; ++i) {
    EXPECT_EQ(section.getPrintedPageLabelForPage(i - 1).value_or("none"), "(" + std::to_string(i) + ")");
    EXPECT_EQ(section.getPageForAnchor(idOf(i)).value_or(9999), i - 1);
  }
}

// A jump to a printed page of a chapter still being laid out: the answer comes before the end, and does not change.
TEST_F(PrintedPagesTest, ABuildNamesThePageOfAMarkAsSoonAsItIsKnown) {
  const auto epub = syntheticBook(work, 0, bodyOf(Marks::Named));
  Section section(epub, 0, renderer);
  std::optional<uint16_t> known;
  int steps = 0;
  {
    const host_clock::Ticking tick(1);
    while (section.stepSectionBuild(shortPages(), /*budgetMs=*/1) == Section::BuildStep::More) {
      ++steps;
      const auto now = section.activeBuildPageForAnchor(idOf(21));
      if (known) {
        ASSERT_EQ(now, known);
      }
      known = now;
    }
  }
  ASSERT_GT(steps, 1);
  ASSERT_TRUE(known.has_value());
  EXPECT_EQ(*known, 10);
  ASSERT_TRUE(section.loadSectionFile(shortPages()));
  EXPECT_EQ(section.getPageForAnchor(idOf(21)).value_or(9999), 10);
}

// As many marks as a chapter keeps ids: the others, a note's or a contents entry's, are all kept beside them.
TEST_F(PrintedPagesTest, TheMarksIdsTakeNoRoomFromTheOthers) {
  constexpr int kMarks = 1100;
  std::string body;
  for (int i = 1; i <= kMarks; ++i) {
    const std::string n = std::to_string(i);
    body += (i % 100 == 0 ? "<p id=\"note" + n + "\">" : std::string("<p>")) + "<span id=\"p" + n +
            "\" epub:type=\"pagebreak\" title=\"" + n + "\"></span>word</p>\n";
  }
  const auto epub = syntheticBook(work, 0, body);
  Section section(epub, 0, renderer);
  ASSERT_TRUE(section.createSectionFile(shortPages(), {}, /*skipEviction=*/true));
  ASSERT_TRUE(section.loadSectionFile(shortPages()));
  EXPECT_FALSE(section.isSimplified());
  for (int i = 100; i <= kMarks; i += 100) {
    const std::string n = std::to_string(i);
    EXPECT_EQ(section.getPageForAnchor("note" + n).value_or(9999), (i - 1) / 2) << n;
    EXPECT_EQ(section.getPageForAnchor("p" + n).value_or(9999), (i - 1) / 2) << n;
  }
}

// One that nothing follows is on the last page there is.
TEST_F(PrintedPagesTest, ANumberNothingFollowsIsOnTheLastPage) {
  for (int n = 0; n < 4; ++n) {
    SCOPED_TRACE(n);
    std::string body;
    for (int i = 0; i <= n; ++i) body += "<p>text</p>";
    const auto epub = syntheticBook(work, n, body + "<div epub:type=\"pagebreak\" id=\"end\" title=\"42\"></div>");
    Section section(epub, 0, renderer);
    ASSERT_TRUE(section.createSectionFile(shortPages(), {}, /*skipEviction=*/true));
    ASSERT_TRUE(section.loadSectionFile(shortPages()));
    EXPECT_EQ(section.getPageForAnchor("end").value_or(9999), section.pageCount - 1);
    EXPECT_EQ(section.getPrintedPageLabelForPage(section.pageCount - 1).value_or("none"), "(42)");
  }
}

// Printed pages without text: their numbers are all on the page of the text after them, also of a run longer than what
// is held.
TEST_F(PrintedPagesTest, MarksWithNoTextBetweenThem) {
  const auto barsOf = [this](const int index, const int marks) {
    std::string body = "<p>one</p><p>two</p><p>";
    for (int i = 1; i <= marks; ++i) {
      body += "<span epub:type=\"pagebreak\" title=\"" + std::to_string(i) + "\"></span>";
    }
    return bars(syntheticBook(work, index, body + "three</p><p>four</p>"));
  };
  EXPECT_EQ(barsOf(0, 5), (std::vector<std::string>{"-", "(1/5)"}));
  EXPECT_EQ(barsOf(1, 100), (std::vector<std::string>{"-", "(1/100)"}));
}

// The bar is drawn anew with every notice, clock minute and battery step, and on the C3 the card shares the panel's
// bus.
TEST_F(PrintedPagesTest, TheLabelsOfAPageAreReadOnceAndAFailedReadIsNotKept) {
  const auto epub = syntheticBook(work, 0, bodyOf(Marks::Named));
  Section section(epub, 0, renderer);
  ASSERT_TRUE(section.createSectionFile(shortPages(), {}, /*skipEviction=*/true));
  ASSERT_TRUE(section.loadSectionFile(shortPages()));

  HalFile::failReadsFrom = 0;
  EXPECT_FALSE(section.getPrintedPageLabelForPage(100).has_value());
  EXPECT_FALSE(section.getNearestPrintedPageLabelAtOrBefore(100).has_value());
  HalFile::failReadsFrom = -1;
  EXPECT_EQ(section.getPrintedPageLabelForPage(100).value_or("none"), "(201/202)");

  // The page on screen and the one drawn ahead, by turns.
  EXPECT_EQ(section.getPrintedPageLabelForPage(101).value_or("none"), "(203/204)");
  const size_t opens = HalFile::opens;
  for (int i = 0; i < 5; ++i) {
    EXPECT_EQ(section.getPrintedPageLabelForPage(100).value_or("none"), "(201/202)");
    EXPECT_EQ(section.getNearestPrintedPageLabelAtOrBefore(101).value_or("none"), "204");
  }
  EXPECT_EQ(HalFile::opens, opens);
}

TEST_F(PrintedPagesTest, AChapterWithoutLabelsIsNotAskedForThem) {
  const auto epub = syntheticBook(work, 0, bodyOf(Marks::None));
  Section section(epub, 0, renderer);
  ASSERT_TRUE(section.createSectionFile(shortPages(), {}, /*skipEviction=*/true));
  EXPECT_FALSE(fs::exists(Epub::spineCacheDir(epub->getCachePath(), 0) + "/marks_0.tmp"));
  ASSERT_TRUE(section.loadSectionFile(shortPages()));
  const size_t opens = HalFile::opens;
  EXPECT_FALSE(section.getPrintedPageLabelForPage(100).has_value());
  EXPECT_FALSE(section.getNearestPrintedPageLabelAtOrBefore(100).has_value());
  EXPECT_EQ(HalFile::opens, opens);
}

// Without ids: a chapter whose ids the card does not take is not kept (SectionTables).
TEST_F(PrintedPagesTest, LabelsTheCardDoesNotTakeAreLostNotTheChapter) {
  std::string body;
  for (int i = 1; i <= kPrinted; ++i) {
    body += "<p><span epub:type=\"pagebreak\" title=\"" + labelOf(i) + "\"></span>word</p>\n";
  }
  const auto epub = syntheticBook(work, 0, body);
  // A folder where their file goes: it does not open.
  fs::create_directories(Epub::spineCacheDir(epub->getCachePath(), 0) + "/marks_0.tmp");
  Section section(epub, 0, renderer);
  ASSERT_TRUE(section.createSectionFile(shortPages(), {}, /*skipEviction=*/true));
  EXPECT_EQ(section.pageCount, kPrinted / 2);
  ASSERT_TRUE(section.loadSectionFile(shortPages()));
  EXPECT_TRUE(section.isSimplified());
  EXPECT_FALSE(section.isTruncatedCache());
  EXPECT_FALSE(section.getNearestPrintedPageLabelAtOrBefore(section.pageCount - 1).has_value());
}

TEST_F(PrintedPagesTest, ABuildLeavesNoFileOfMarksBehind) {
  const auto epub = syntheticBook(work, 0, bodyOf(Marks::Named));
  const std::string spill = Epub::spineCacheDir(epub->getCachePath(), 0) + "/marks_0.tmp";
  Section section(epub, 0, renderer);
  {
    const host_clock::Ticking tick(1);
    for (int i = 0; i < 20000 && !fs::exists(spill); ++i) {
      if (section.stepSectionBuild(shortPages(), /*budgetMs=*/1) != Section::BuildStep::More) break;
    }
  }
  ASSERT_TRUE(section.hasActiveBuild());
  ASSERT_TRUE(fs::exists(spill)) << "the build did not come to a label before its end";
  section.abortSectionBuild();
  EXPECT_FALSE(fs::exists(spill));

  ASSERT_TRUE(section.createSectionFile(shortPages(), {}, /*skipEviction=*/true));
  EXPECT_FALSE(fs::exists(spill));
}

// --- The list by itself ------------------------------------------------------------------------

TEST_F(PrintedPagesTest, OnlyTheChaptersOwnEntriesCount) {
  writeList(work.string(), {{"a.xhtml", "p1", "1"},
                            {"heading.xhtml", "", "2"},
                            {"heading.xhtml", "p3", "3"},
                            {"b.xhtml", "", "4"},
                            {"b.xhtml", "p5", "5"},
                            {"c.xhtml", "p5", "6"},
                            {"b.xhtml", "p7", "7"}});
  ChapterPageList list;
  list.open(work.string(), "b.xhtml", "heading.xhtml");
  EXPECT_EQ(list.startLabel(), "2") << "the first of the two files' starts";
  std::string label;
  for (const auto& [id, expected] : {std::pair<const char*, const char*>{"p7", "7"}, {"p3", "3"}, {"p5", "5"}}) {
    ASSERT_TRUE(list.find(id, label)) << id;
    EXPECT_EQ(label, expected);
  }
  EXPECT_FALSE(list.find("p1", label)) << "another chapter's";

  ChapterPageList none;
  none.open(work.string(), "d.xhtml", "");
  EXPECT_TRUE(none.startLabel().empty());
  EXPECT_FALSE(none.find("p1", label));
}

TEST_F(PrintedPagesTest, AnIdIsFoundHoweverTheListEscapesIt) {
  // The parser looks for a chapter's ids as FsHelpers::placeName() gives them.
  writeList(work.string(), {{"b.xhtml", "seite%201", "1"},
                            {"b.xhtml", "%E9%A0%81", "2"},
                            {"b.xhtml", "seite 3", "3"},
                            {"b.xhtml", "100%", "4"}});
  ChapterPageList list;
  list.open(work.string(), "b.xhtml", "");
  std::string label;
  for (const auto& [id, expected] :
       {std::pair<const char*, const char*>{"seite 1", "1"}, {"\xE9\xA0\x81", "2"}, {"seite 3", "3"}, {"100%", "4"}}) {
    EXPECT_TRUE(list.find(id, label)) << id;
    EXPECT_EQ(label, expected);
  }
}

TEST_F(PrintedPagesTest, AnEntryNoReaderTakesDoesNotHideTheOthers) {
  const std::string endless(5000, 'x');
  writeList(work.string(), {{"b.xhtml", "p1", "1"}, {"b.xhtml", "p2", endless}, {"b.xhtml", "p3", "3"}});
  ChapterPageList list;
  list.open(work.string(), "b.xhtml", "");
  std::string label;
  EXPECT_TRUE(list.find("p1", label));
  EXPECT_FALSE(list.find("p2", label));
  EXPECT_TRUE(list.find("p3", label));

  const auto epub = syntheticBook(work, 0,
                                  "<p><span epub:type=\"pagebreak\" title=\"1\"/>one</p><p><span "
                                  "epub:type=\"pagebreak\" title=\"" +
                                      endless + "\"/>two</p><p><span epub:type=\"pagebreak\" title=\"3\"/>three</p>");
  const auto shown = bars(epub);
  ASSERT_EQ(shown.size(), 2u);
  EXPECT_TRUE(shown[0].starts_with("(1")) << "with as much of the endless one as the parser keeps";
  EXPECT_EQ(shown[1], "(3)");
}

TEST_F(PrintedPagesTest, OtherIdsOfTheChapterCostHardlyAnyReading) {
  writeList(work.string(), listOf("b.xhtml"));
  const size_t size = fs::file_size(work / "pagelist.bin");
  ChapterPageList list;
  list.open(work.string(), "b.xhtml", "");
  std::string label;
  size_t before = HalFile::bytesRead;
  for (int i = 1; i <= kPrinted; ++i) {
    ASSERT_TRUE(list.find(idOf(i), label)) << i;
    ASSERT_EQ(label, labelOf(i));
  }
  EXPECT_LE(HalFile::bytesRead - before, static_cast<size_t>(kPrinted) * 256) << "each is where the one before ended";

  before = HalFile::bytesRead;
  int found = 0;
  for (int i = 1; i <= 2000; ++i) found += list.find("kobo-like-" + std::to_string(i), label) ? 1 : 0;
  EXPECT_EQ(found, 0);
  EXPECT_LE(HalFile::bytesRead - before, 20 * (size + 512)) << "20 in 2,000 may pass the filter";
}

TEST_F(PrintedPagesTest, AReadThatFailsIsTriedAgain) {
  writeList(work.string(), listOf("b.xhtml"));
  ChapterPageList list;
  HalFile::failReadAt = 0;
  HalFile::failReadAtTimes = 1;
  list.open(work.string(), "b.xhtml", "");
  HalFile::failReadAt = -1;
  std::string label;
  ASSERT_TRUE(list.find("p1", label));
  HalFile::failOneReadFrom = 0;
  EXPECT_TRUE(list.find("p2", label));
  EXPECT_EQ(label, "2");
  HalFile::failOneReadFrom = -1;
  HalFile::failReadsFrom = 0;
  EXPECT_FALSE(list.find("p3", label));
  HalFile::failReadsFrom = -1;
  EXPECT_TRUE(list.find("p3", label));
}
