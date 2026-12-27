// A turn off a page laid out alone (PagePreview.h) once its chapter is laid out anew behind it, on chapters built and
// read back. Text next to that page is found by its offset; a picture, a rule, a table or an item's marker has none of
// its own, and is found by the element of the page next to it (EpubNavigationTarget::turnOff, PageElementKey.h). What
// must hold for any chapter: a turn passes nothing over.
#include <Arduino.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

#include "Epub.h"
#include "Epub/Page.h"
#include "Epub/PagePreview.h"
#include "Epub/Section.h"
#include "GfxRenderer.h"
#include "SyntheticBook.h"
#include "esp_heap_caps.h"  // HostFreeHeap, HostLargestFreeBlock
#include "src/activities/reader/EpubNavigationTarget.h"
#include "src/activities/reader/LayoutPreviewPages.h"
#include "src/activities/reader/PageElementKey.h"
#include "src/activities/reader/PageStart.h"

namespace fs = std::filesystem;

namespace {

using Starts = PagePreviewFinder::Starts;
using Tokens = std::vector<std::string>;

constexpr bool kOn = true;
constexpr bool kBack = false;

// Ten lines of 24 on a page.
Section::BuildParams params(const uint16_t width = 300, const int spacingPercent = 100) {
  Section::BuildParams p;
  p.fontId = 1;
  p.lineCompression = spacingPercent == 100 ? TextScale() : TextScale::percent(spacingPercent);
  p.viewportWidth = width;
  p.viewportHeight = 240;
  p.embeddedStyle = true;
  p.fontSizeNormalization = true;
  return p;
}

// A page's content in order: its words, "*" for an item's marker, a picture by its alt text and a rule as "<hr>".
Tokens tokensOf(const Page& page) {
  Tokens out;
  const auto addWords = [&out](const TextBlock& line) {
    for (uint16_t w = 0; w < line.wordCount(); ++w) {
      const std::string word = line.wordText(w);
      out.push_back(word == "\xe2\x80\xa2" ? "*" : word);
    }
  };
  const auto addPicture = [&out](const ImageBlock& picture) { out.push_back("<" + picture.getAltText() + ">"); };
  for (const auto& el : page.elements) {
    switch (el->getTag()) {
      case TAG_PageBox:
        break;
      case TAG_PageLine:
        addWords(*static_cast<const PageLine&>(*el).getBlock());
        break;
      case TAG_PageImage:
        addPicture(static_cast<const PageImage&>(*el).getImageBlock());
        break;
      case TAG_PageHR:
        out.push_back("<hr>");
        break;
      case TAG_PageTable:
        for (const auto& row : static_cast<const PageTableFragment&>(*el).getRows()) {
          for (const auto& cell : row.cells) {
            for (const auto& line : cell.lines) addWords(*line);
            for (const auto& image : cell.images) addPicture(*image);
          }
        }
        break;
    }
  }
  return out;
}

std::string joined(const Tokens& tokens) {
  std::string text;
  for (const std::string& token : tokens) text += (text.empty() ? "" : " ") + token;
  return text;
}

std::unique_ptr<Page> pageOf(Section& section, const int page) {
  section.currentPage = page;
  return section.loadPageFromSectionFile();
}

std::string textOf(Section& section, const int page) {
  const auto shown = pageOf(section, page);
  return shown ? joined(tokensOf(*shown)) : "(no page)";
}

// All pages, with " | " between two.
std::string shape(Section& section) {
  std::string out;
  for (int page = 0; page < section.pageCount; ++page) out += (page > 0 ? " | " : "") + textOf(section, page);
  return out;
}

// "l1 l2 l3", and the paragraphs of a line each that give them.
std::string words(const std::string& name, const int from, const int to) {
  Tokens out;
  for (int i = from; i <= to; ++i) out.push_back(name + std::to_string(i));
  return joined(out);
}
std::string lines(const std::string& name, const int from, const int to) {
  std::string out;
  for (int i = from; i <= to; ++i) out += "<p>" + name + std::to_string(i) + "</p>";
  return out;
}

std::string image(const std::string& name) { return "<img src=\"" + name + ".png\" alt=\"" + name + "\"/>"; }
std::string picture(const std::string& name) { return "<p>" + image(name) + "</p>"; }
std::string row(const std::string& cell) { return "<tr><td>" + cell + "</td></tr>"; }
// A picture that is not in the book is set as the line that names it: "[Image: x]".
std::string missing(const std::string& alt) { return "<img src=\"missing.png\" alt=\"" + alt + "\"/>"; }
std::string named(const std::string& alt) { return "<p>" + missing(alt) + "</p>"; }

SyntheticFile png(const std::string& name, const int width, const int height) {
  return {name + ".png", "image/png", syntheticPngHeader(width, height)};
}

// Heights of ten lines, a page's; of four; and a row's, 80 with what is around it.
std::vector<SyntheticFile> pictures() {
  return {png("full", 300, 240), png("tall", 100, 200), png("tall2", 100, 200), png("half", 100, 96),
          png("orn", 100, 60),   png("r1", 70, 70),     png("r2", 70, 70),      png("r3", 70, 70)};
}

// The visible text of `body` before `element`.
uint32_t textBefore(const std::string& body, const std::string& element) {
  const size_t end = body.find(element);
  EXPECT_NE(std::string::npos, end) << element;
  uint32_t text = 0;
  bool tag = false;
  for (size_t i = 0; i < end && i < body.size(); ++i) {
    if (body[i] == '<') tag = true;
    if (!tag && !std::isspace(static_cast<unsigned char>(body[i]))) ++text;
    if (body[i] == '>') tag = false;
  }
  return text;
}

class PreviewTurn : public ::testing::Test {
 protected:
  void SetUp() override {
    work_ = fs::temp_directory_path() / ("preview_turn_" + std::to_string(getpid()));
    fs::remove_all(work_);
    fs::create_directories(work_);
  }
  void TearDown() override {
    laidOut_.reset();
    chapter_.reset();
    epub_.reset();
    std::error_code ignored;
    fs::remove_all(work_, ignored);
  }

  // A book of one chapter, laid out whole.
  void open(const std::string& body, const std::vector<SyntheticFile>& files = pictures(),
            const Section::BuildParams& layout = params()) {
    laidOut_.reset();
    chapter_.reset();
    body_ = body;
    layout_ = layout;
    epub_ = syntheticBook(work_, books_++, body, files);
    chapter_ = std::make_unique<Section>(epub_, 0, renderer_);
    ASSERT_TRUE(chapter_->createSectionFile(layout_, {}, /*skipEviction=*/true));
    ASSERT_TRUE(chapter_->loadSectionFile(layout_));
    html_ = Section::sectionHtmlCachePath(epub_->getCachePath(), 0);
  }

  // The page at place_ laid out alone.
  void layOut() {
    laidOut_.reset();  // its file is the next one's too
    laidOut_ = std::make_unique<Section>(epub_, 0, renderer_);
    laidOut_->setPagePreview(&place_);
    ASSERT_TRUE(laidOut_->createSectionFile(layout_, {}, /*skipEviction=*/true));
    const auto page = pageOf(*laidOut_, 0);
    ASSERT_TRUE(page);
    shown_ = tokensOf(*page);
  }
  // The page that starts with `starts` at the text offset, as the reader looks for it when the tab opens.
  void findPlace(const uint32_t offset, const Starts starts, const bool atBreak = false) {
    PagePreviewFinder finder;
    ASSERT_TRUE(finder.begin(html_, offset, starts, nullptr, atBreak));
    ASSERT_EQ(PagePreviewFinder::Step::Found, finder.step(0));
    place_ = finder.found();
    startsWithPicture_ = starts == Starts::Other;
  }
  // The page that starts at `element` of the body laid out alone, or the chapter's first.
  void alone(const std::string& element, const Starts starts = Starts::Text) {
    ASSERT_NO_FATAL_FAILURE(findPlace(textBefore(body_, element), starts));
    ASSERT_NO_FATAL_FAILURE(layOut());
  }
  void aloneFromTheStart() {
    place_ = PagePreview();
    startsWithPicture_ = false;
    ASSERT_NO_FATAL_FAILURE(layOut());
  }

  // Where a turn off that page goes, as EpubReaderActivity::turnFromPreview has it.
  EpubNavigationTarget turnTo(const bool on) {
    auto target = EpubNavigationTarget::makeVisibleOffset(0);
    target.turnOff(*laidOut_, place_, startsWithPicture_, on);
    return target;
  }
  // The chapter's page for it, from 0; -1 out of the chapter, back.
  std::optional<int> turn(const bool on) { return turnTo(on).pageIn(*chapter_); }

  // The next page laid out alone, as EpubReaderActivity::turnOnAlone has it where the chapter is laid out; nullopt
  // where the turn goes to a page of the chapter.
  std::optional<PagePreview> nextAlone() {
    if (!place_.endsAtText) return std::nullopt;
    const uint16_t at = chapter_->getPageForVisibleTextOffset(place_.end).value_or(0);
    // LayoutPreview::leadsTo
    if (place_.end > 0 && chapter_->getPageForVisibleTextOffset(place_.end - 1) != at) return std::nullopt;
    PagePreviewFinder finder;
    if (!finder.begin(html_, place_.end, Starts::Text, &place_, place_.endsAtBreak) ||
        finder.step(0) != PagePreviewFinder::Step::Found || finder.found().offset != place_.end) {
      ADD_FAILURE() << "no place for the text after [" << joined(shown_) << "]";
      return std::nullopt;
    }
    PagePreview next = finder.found();
    if (!LayoutPreviewPages::movesOn(place_.offset, next.offset, next.pastPicture)) return std::nullopt;
    const uint32_t pageStart = chapter_->getVisibleTextOffsetForPage(at).value_or(0);
    const uint32_t nextStart = chapter_->getVisibleTextOffsetAfterPage(at).value_or(0);
    const auto ending = LayoutPreviewPages::endingFrom(next.offset, pageStart, nextStart);
    if (ending == LayoutPreviewPages::Ending::AtNextPage) next.breakAt = nextStart;
    next.shorter = ending == LayoutPreviewPages::Ending::Shorter;
    return next;
  }

  struct Walked {
    int books = 0;
    int pages = 0;
    int onByElement = 0;             // turns on that looked for the page's last element
    int backByElement = 0;           // and back for its first
    int whileBuilding = 0;           // turns answered by a build that had not come to its end
    std::vector<std::string> again;  // turns on to a page with nothing new
  };
  void walk(const std::string& body, const std::vector<SyntheticFile>& files, const Section::BuildParams& before,
            const Section::BuildParams& after, Walked& out);
  void walkPages(const std::string& body, const std::vector<SyntheticFile>& files, const Section::BuildParams& before,
                 const Section::BuildParams& after, Walked& out);

  fs::path work_;
  int books_ = 0;
  GfxRenderer renderer_;
  Section::BuildParams layout_;
  std::shared_ptr<Epub> epub_;
  std::string body_;
  std::string html_;  // the chapter's file
  std::unique_ptr<Section> chapter_;

  PagePreview place_;
  bool startsWithPicture_ = false;
  std::unique_ptr<Section> laidOut_;
  Tokens shown_;  // what is on it
};

// What the chapter's file has to draw, in order, each with where it stands there. For the markup of these tests.
struct Source {
  Tokens tokens;
  std::vector<size_t> at;

  explicit Source(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    const std::string html{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    size_t pos = html.find("<body");
    while (pos < html.size()) {
      if (html[pos] == '<') {
        const size_t end = html.find('>', pos);
        addTag(html.substr(pos, end - pos), pos);
        pos = end == std::string::npos ? end : end + 1;
      } else if (std::isspace(static_cast<unsigned char>(html[pos]))) {
        ++pos;
      } else {
        const size_t end = html.find_first_of("< \n", pos);
        add(html.substr(pos, end - pos), pos);
        pos = end;
      }
    }
  }
  // The first one a page that starts there in the file can have.
  size_t from(const size_t begin) const {
    return static_cast<size_t>(std::lower_bound(at.begin(), at.end(), begin) - at.begin());
  }
  std::string slice(const size_t from, const size_t count) const {
    Tokens out;
    for (size_t i = from; i < tokens.size() && i < from + count; ++i) out.push_back(tokens[i]);
    return joined(out);
  }

 private:
  void add(const std::string& token, const size_t pos) {
    tokens.push_back(token);
    at.push_back(pos);
  }
  void addTag(const std::string& tag, const size_t pos) {
    if (tag.rfind("<li", 0) == 0) add("*", pos);
    if (tag.rfind("<hr", 0) == 0) add("<hr>", pos);
    if (tag.rfind("<img", 0) != 0) return;
    const size_t quote = tag.find("alt=\"") + 5;
    const std::string alt = tag.substr(quote, tag.find('"', quote) - quote);
    if (tag.find("missing.png") == std::string::npos) return add("<" + alt + ">", pos);
    const std::string line = "[Image: " + alt + "]";
    for (size_t word = 0; word < line.size();) {
      const size_t end = std::min(line.find(' ', word), line.size());
      add(line.substr(word, end - word), pos);
      word = end + 1;
    }
  }
};

// Every page of the chapter laid out as `before`, laid out alone as `after` and turned off, on and back.
void PreviewTurn::walk(const std::string& body, const std::vector<SyntheticFile>& files,
                       const Section::BuildParams& before, const Section::BuildParams& after, Walked& out) {
  ASSERT_NO_FATAL_FAILURE(open(body, files, after));
  out.books++;
  const Source source(html_);
  std::vector<size_t> starts;  // of the chapter's pages in it, and its end
  Tokens all;
  for (int n = 0; n < chapter_->pageCount; ++n) {
    const auto page = pageOf(*chapter_, n);
    ASSERT_TRUE(page);
    starts.push_back(all.size());
    for (std::string& token : tokensOf(*page)) all.push_back(std::move(token));
  }
  starts.push_back(all.size());
  ASSERT_EQ(joined(source.tokens), joined(all)) << "the chapter's pages hold the chapter";

  struct Turned {
    EpubNavigationTarget target;
    std::optional<int> landed;
    std::string from;
    std::optional<int> whileBuilding;
  };
  std::vector<Turned> turned;

  Section old(epub_, 0, renderer_);
  ASSERT_TRUE(old.createSectionFile(before, {}, /*skipEviction=*/true) && old.loadSectionFile(before));
  for (int n = 0; n < old.pageCount; ++n) {
    const auto page = pageOf(old, n);
    ASSERT_TRUE(page);
    SCOPED_TRACE("page " + std::to_string(n) + " [" + joined(tokensOf(*page)) + "]");
    if (n == 0) {
      place_ = PagePreview();
      startsWithPicture_ = false;
    } else {
      ASSERT_NO_FATAL_FAILURE(findPlace(old.getVisibleTextOffsetForPage(static_cast<uint16_t>(n)).value_or(0),
                                        PageStart(*page).starts, page->startsAtBreak));
    }
    ASSERT_NO_FATAL_FAILURE(layOut());
    out.pages++;
    const size_t first = source.from(place_.begin);
    ASSERT_EQ(source.slice(first, shown_.size()), joined(shown_));

    // Back: what is before the page is on the one gone to, or on one before that. That one can start inside the page or
    // right after it, where the item's marker the page starts with is like another one there.
    int back = -1;
    if (!place_.fromStart() && !(place_.offset == 0 && startsWithPicture_)) {
      const auto target = turnTo(kBack);
      out.backByElement += target.turn == EpubNavigationTarget::Turn::Back;
      const auto landed = target.pageIn(*chapter_);
      ASSERT_TRUE(landed);
      turned.push_back({target, landed, "back from [" + joined(shown_) + "]", std::nullopt});
      back = *landed;
    }
    ASSERT_LT(back, chapter_->pageCount);
    if (back < 0) {
      EXPECT_EQ(0u, first) << "leaves the chapter from [" << joined(shown_) << "]";
    } else {
      const std::string way = "back from [" + joined(shown_) + "] to [" + textOf(*chapter_, back) + "]";
      EXPECT_GE(starts[back + 1], first) << way;
      EXPECT_LE(starts[back], first + shown_.size()) << way;
    }

    // On: over pages laid out alone to a page of the chapter, which starts before the first thing not yet shown.
    size_t covered = first + shown_.size();
    for (int turns = 0; place_.end != UINT32_MAX; ++turns) {
      ASSERT_LT(turns, 40) << "does not come to the chapter's own pages";
      if (const auto next = nextAlone()) {
        place_ = *next;
        startsWithPicture_ = false;
        ASSERT_NO_FATAL_FAILURE(layOut());
        const size_t from = source.from(place_.begin);
        ASSERT_EQ(source.slice(from, shown_.size()), joined(shown_));
        EXPECT_LE(from, covered) << "on to [" << joined(shown_) << "]";
        covered = std::max(covered, from + shown_.size());
        continue;
      }
      const auto target = turnTo(kOn);
      out.onByElement += target.turn == EpubNavigationTarget::Turn::Forward;
      const auto landed = target.pageIn(*chapter_);
      ASSERT_TRUE(landed);
      turned.push_back({target, landed, "on from [" + joined(shown_) + "]", std::nullopt});
      ASSERT_TRUE(*landed >= 0 && *landed < chapter_->pageCount) << *landed;
      EXPECT_LE(starts[*landed], covered)
          << "on from [" << joined(shown_) << "] to [" << textOf(*chapter_, *landed) << "]";
      break;
    }
    if (place_.end == UINT32_MAX) {
      EXPECT_EQ(source.tokens.size(), covered) << "[" << joined(shown_) << "] ends the chapter";
    }
  }

  // The same turns while the chapter is still being laid out, as when a change of the layout is a moment old: the
  // first answer takes the reader there, so it has to be the finished chapter's.
  chapter_.reset();
  Section live(epub_, 0, renderer_);
  auto step = Section::BuildStep::More;
  int pages = -1;
  {
    const host_clock::Ticking tick(1);
    for (int i = 0; i < 200000 && step != Section::BuildStep::Done && step != Section::BuildStep::Failed; ++i) {
      step = live.stepSectionBuild(after, /*budgetMs=*/1);
      if (!live.hasActiveBuild() || live.activeBuildPageCount() == pages) continue;
      pages = live.activeBuildPageCount();
      for (Turned& turn : turned) {
        if (!turn.whileBuilding) turn.whileBuilding = turn.target.pageIn(live);
      }
    }
  }
  ASSERT_EQ(Section::BuildStep::Done, step);
  for (const Turned& turn : turned) {
    if (!turn.whileBuilding) continue;
    out.whileBuilding++;
    EXPECT_EQ(turn.landed, turn.whileBuilding) << turn.from << " while the chapter is laid out";
  }
}

// Every page of the chapter laid out as `before`, turned off into the chapter laid out as `after`, on and back
// (EpubNavigationTarget::turnOffPage).
void PreviewTurn::walkPages(const std::string& body, const std::vector<SyntheticFile>& files,
                            const Section::BuildParams& before, const Section::BuildParams& after, Walked& out) {
  ASSERT_NO_FATAL_FAILURE(open(body, files, after));
  out.books++;
  const auto startsOf = [](Section& section) {
    std::vector<size_t> starts = {0};
    for (int n = 0; n < section.pageCount; ++n) {
      const auto page = pageOf(section, n);
      starts.push_back(starts.back() + (page ? tokensOf(*page).size() : 0));
    }
    return starts;
  };
  const std::vector<size_t> starts = startsOf(*chapter_);
  Section old(epub_, 0, renderer_);
  ASSERT_TRUE(old.createSectionFile(before, {}, /*skipEviction=*/true) && old.loadSectionFile(before));
  const std::vector<size_t> oldStarts = startsOf(old);
  ASSERT_EQ(starts.back(), oldStarts.back()) << "both layouts hold the chapter";

  for (int n = 0; n < old.pageCount; ++n) {
    const std::string left = "page " + std::to_string(n) + " [" + textOf(old, n) + "]";
    SCOPED_TRACE(left);
    out.pages++;
    for (const bool on : {true, false}) {
      old.currentPage = n;
      const auto target = EpubNavigationTarget::turnOffPage(old, 0, on);
      EXPECT_EQ(old.currentPage, n);
      if (on ? n + 1 == old.pageCount : n == 0) {
        EXPECT_FALSE(target) << "leaves the chapter";
        continue;
      }
      ASSERT_TRUE(target);
      (on ? out.onByElement : out.backByElement) += target->turn != EpubNavigationTarget::Turn::None;
      target->resolveInto(*chapter_, 0);
      const int landed = chapter_->currentPage;
      const std::string way = std::string(on ? "on" : "back") + " to [" + textOf(*chapter_, landed) + "]";
      if (on) {
        EXPECT_LE(starts[landed], oldStarts[n + 1]) << way << " passes something over";
        EXPECT_GT(starts[landed + 1], oldStarts[n]) << way << " goes back";
        if (starts[landed + 1] <= oldStarts[n + 1]) {
          EXPECT_NE(target->turn, EpubNavigationTarget::Turn::None) << way << " shows nothing new, though it is text";
          out.again.push_back(left + " " + way);
        }
      } else {
        EXPECT_GE(starts[landed + 1], oldStarts[n]) << way << " passes something over";
        EXPECT_LE(starts[landed], oldStarts[n + 1]) << way << " goes on";
      }
    }
  }
}

}  // namespace

// --- on: the page with what comes next ---------------------------------------------------------

TEST_F(PreviewTurn, OnFromAnItemsMarkerToItsPicture) {
  ASSERT_NO_FATAL_FAILURE(open(lines("l", 1, 9) + "<ul><li>" + picture("full") + "</li></ul><p>b1</p>"));
  ASSERT_EQ(words("l", 1, 9) + " * | <full> | b1", shape(*chapter_));
  ASSERT_NO_FATAL_FAILURE(alone("<ul>"));
  ASSERT_EQ("*", joined(shown_));
  EXPECT_FALSE(place_.endsAtText);
  EXPECT_EQ(1, turn(kOn));
}

TEST_F(PreviewTurn, OnToThePictureAnItemsMarkerFollows) {
  ASSERT_NO_FATAL_FAILURE(
      open(lines("l", 1, 15) + picture("half") + "<ul><li>" + picture("full") + "</li></ul><p>b1</p>"));
  ASSERT_EQ(words("l", 1, 10) + " | " + words("l", 11, 15) + " <half> * | <full> | b1", shape(*chapter_));
  ASSERT_NO_FATAL_FAILURE(alone("<p>l6</p>"));
  ASSERT_EQ(words("l", 6, 15), joined(shown_));
  EXPECT_EQ(1, turn(kOn));
}

TEST_F(PreviewTurn, OnToThePictureAPicturesNameFollows) {
  ASSERT_NO_FATAL_FAILURE(open(lines("l", 1, 15) + picture("half") + named("x") + "<p>b1</p>"));
  ASSERT_EQ(words("l", 1, 10) + " | " + words("l", 11, 15) + " <half> [Image: x] | b1", shape(*chapter_));
  ASSERT_NO_FATAL_FAILURE(alone("<p>l6</p>"));
  ASSERT_EQ(words("l", 6, 15), joined(shown_));
  EXPECT_EQ(1, turn(kOn));
}

TEST_F(PreviewTurn, OnToATableOfAPicture) {
  ASSERT_NO_FATAL_FAILURE(
      open(lines("l", 1, 12) + "<table>" + row(image("r1")) + "</table>" + picture("full") + "<p>b1</p>"));
  ASSERT_EQ(words("l", 1, 10) + " | l11 l12 <r1> | <full> | b1", shape(*chapter_));
  ASSERT_NO_FATAL_FAILURE(alone("<p>l3</p>"));
  ASSERT_EQ(words("l", 3, 12), joined(shown_));
  EXPECT_EQ(1, turn(kOn));
}

// The item's page starts at the offset of the next item's, which the lookup answers.
TEST_F(PreviewTurn, OnToAnItemsPageAndTheNext) {
  ASSERT_NO_FATAL_FAILURE(open(picture("tall2") + "<p>aaa</p><ul><li>" + picture("tall") + "</li><li>bbb</li></ul>"));
  ASSERT_EQ("<tall2> aaa | * <tall> | * bbb", shape(*chapter_));
  ASSERT_EQ(2, chapter_->getPageForVisibleTextOffset(3));
  ASSERT_NO_FATAL_FAILURE(aloneFromTheStart());
  EXPECT_FALSE(place_.endsAtText);
  EXPECT_EQ(1, turn(kOn));
  ASSERT_NO_FATAL_FAILURE(alone("<ul>"));
  ASSERT_EQ("* <tall>", joined(shown_));
  EXPECT_TRUE(place_.endsAtText);
  EXPECT_EQ(2, turn(kOn));
}

// The page is the chapter's own: its last element ends that one, and the next has the next.
TEST_F(PreviewTurn, OnFromAPictureToTheNext) {
  ASSERT_NO_FATAL_FAILURE(open(lines("l", 1, 3) + picture("half") + picture("full") + "<p>b1</p>"));
  ASSERT_EQ("l1 l2 l3 <half> | <full> | b1", shape(*chapter_));
  ASSERT_NO_FATAL_FAILURE(aloneFromTheStart());
  ASSERT_EQ("l1 l2 l3 <half>", joined(shown_));
  EXPECT_EQ(1, turn(kOn));
}

// The chapter's page has two of the table's rows, the one laid out alone the first.
TEST_F(PreviewTurn, OnToTheNextRowOfATableOfPictures) {
  ASSERT_NO_FATAL_FAILURE(open(lines("l", 1, 12) + "<table>" + row(image("r1")) + row(image("r2")) + row(image("r3")) +
                               "</table><p>b1</p>"));
  ASSERT_EQ(words("l", 1, 10) + " | l11 l12 <r1> <r2> | <r3> b1", shape(*chapter_));
  ASSERT_NO_FATAL_FAILURE(alone("<p>l7</p>"));
  ASSERT_EQ(words("l", 7, 12) + " <r1>", joined(shown_));
  EXPECT_EQ(1, turn(kOn));
}

// The lines of a picture's name are one text to the offset, so the page's end can be between two of them.
TEST_F(PreviewTurn, OnFromTheMiddleOfAPicturesName) {
  ASSERT_NO_FATAL_FAILURE(open(lines("l", 1, 8) + named(words("a", 1, 40)) + "<p>b1</p>"));
  ASSERT_EQ(2, chapter_->pageCount) << shape(*chapter_);
  ASSERT_NO_FATAL_FAILURE(aloneFromTheStart());
  ASSERT_EQ(textOf(*chapter_, 0), joined(shown_));
  ASSERT_EQ('a', shown_.back()[0]) << "the name begins on the first page: " << joined(shown_);
  ASSERT_NE("a40]", shown_.back()) << "and ends on the second";
  EXPECT_FALSE(place_.endsAtText);
  EXPECT_EQ(1, turn(kOn));
}

// The same picture twice: with nothing between, and with a line. The first one found is not always the page's last, and
// then the page is shown again.
TEST_F(PreviewTurn, OnFromAnOrnamentThatComesTwice) {
  ASSERT_NO_FATAL_FAILURE(open(lines("l", 1, 6) + picture("orn") + picture("orn") + picture("half") + "<p>b1</p>"));
  ASSERT_EQ(words("l", 1, 6) + " <orn> | <orn> <half> b1", shape(*chapter_));
  ASSERT_NO_FATAL_FAILURE(aloneFromTheStart());
  ASSERT_EQ(words("l", 1, 6) + " <orn>", joined(shown_));
  EXPECT_EQ(1, turn(kOn));
  ASSERT_NO_FATAL_FAILURE(alone("<p>l3</p>"));
  ASSERT_EQ(words("l", 3, 6) + " <orn> <orn>", joined(shown_));
  EXPECT_EQ(1, turn(kOn));

  ASSERT_NO_FATAL_FAILURE(
      open(lines("l", 1, 5) + picture("orn") + "<p>m1</p>" + picture("orn") + picture("half") + "<p>b1</p>"));
  ASSERT_EQ(words("l", 1, 5) + " <orn> m1 | <orn> <half> b1", shape(*chapter_));
  ASSERT_NO_FATAL_FAILURE(alone("<p>l2</p>"));
  ASSERT_EQ(words("l", 2, 5) + " <orn> m1 <orn>", joined(shown_));
  EXPECT_EQ(0, turn(kOn));
}

// The name starts a line, with the text of its paragraph after it on that line. The text has the name's offset, and a
// page begun at the text would leave the name out.
TEST_F(PreviewTurn, OnToAPicturesNameInsideAParagraph) {
  for (const std::string space : {" ", ""}) {
    ASSERT_NO_FATAL_FAILURE(open(lines("l", 1, 9) + "<p>aaa" + space + missing("x") + space + "bbb</p>"));
    ASSERT_EQ(words("l", 1, 9) + " aaa | [Image: x] bbb", shape(*chapter_));
    ASSERT_NO_FATAL_FAILURE(aloneFromTheStart());
    ASSERT_EQ(words("l", 1, 9) + " aaa", joined(shown_));
    EXPECT_FALSE(place_.endsAtText);
    EXPECT_EQ(1, turn(kOn));
  }
}

// So has the text after a footnote's text that is shown behind its link, where the first page ends inside that.
TEST_F(PreviewTurn, OnToTheRestOfAFootnotesText) {
  Section::BuildParams withNotes = params();
  withNotes.inlineFootnotePreviews = true;
  ASSERT_NO_FATAL_FAILURE(open(lines("l", 1, 8) + "<p>aaa<a href=\"chapter.xhtml#n1\">1</a> " + words("b", 1, 40) +
                                   "</p><p id=\"n1\">" + words("n", 1, 40) + "</p>",
                               {}, withNotes));
  const std::string second = textOf(*chapter_, 1);
  ASSERT_EQ('n', second[0]) << shape(*chapter_);
  ASSERT_NE(std::string::npos, second.find(" b1 b2 ")) << shape(*chapter_);
  ASSERT_NO_FATAL_FAILURE(aloneFromTheStart());
  EXPECT_FALSE(place_.endsAtText);
  EXPECT_EQ(1, turn(kOn));
}

// The next page can be laid out alone where a line starts with text, though two words have one offset there: the two
// parts Bionic Reading makes of a word, and an item's marker and the text after it.
TEST_F(PreviewTurn, EndsAtTextWhereTwoWordsHaveOneOffset) {
  Section::BuildParams bionic = params();
  bionic.bionicReadingEnabled = true;
  ASSERT_NO_FATAL_FAILURE(open("<p>" + words("word", 1, 200) + "</p>", {}, bionic));
  ASSERT_GT(chapter_->pageCount, 1);
  ASSERT_NO_FATAL_FAILURE(aloneFromTheStart());
  EXPECT_TRUE(place_.endsAtText);

  ASSERT_NO_FATAL_FAILURE(open(lines("l", 1, 10) + "<ul><li>i1 i2 i3</li></ul>"));
  ASSERT_EQ(words("l", 1, 10) + " | * i1 i2 i3", shape(*chapter_));
  ASSERT_NO_FATAL_FAILURE(aloneFromTheStart());
  EXPECT_TRUE(place_.endsAtText);
}

// --- back: the page with what comes before -----------------------------------------------------

TEST_F(PreviewTurn, BackToThePictureBeforeTheText) {
  ASSERT_NO_FATAL_FAILURE(open(lines("l", 1, 10) + picture("half") + lines("b", 1, 2)));
  ASSERT_EQ(words("l", 1, 10) + " | <half> b1 b2", shape(*chapter_));
  ASSERT_NO_FATAL_FAILURE(alone("<p>b1</p>"));
  ASSERT_EQ("b1 b2", joined(shown_));
  EXPECT_EQ(1, turn(kBack));
}

// Two tables: the one laid out alone is not the first on the chapter's first page.
TEST_F(PreviewTurn, BackToTheTableBeforeOnTheFirstPage) {
  ASSERT_NO_FATAL_FAILURE(open("<table>" + row(image("r1")) + "</table><table>" + row("t1") + "</table><p>b1</p>"));
  ASSERT_EQ("<r1> t1 b1", shape(*chapter_));
  ASSERT_NO_FATAL_FAILURE(alone("<table>" + row("t1"), Starts::Table));
  ASSERT_EQ("t1 b1", joined(shown_));
  EXPECT_EQ(0, turn(kBack));
}

// The page of the marker's offset is the last of three that start with it, after the picture shown.
TEST_F(PreviewTurn, BackFromAnItemsMarkerDoesNotGoOn) {
  ASSERT_NO_FATAL_FAILURE(
      open(lines("l", 1, 9) + "<ul><li>" + picture("tall") + "</li><li>" + picture("tall2") + "</li></ul><p>b1</p>"));
  ASSERT_EQ(words("l", 1, 9) + " * | <tall> * | <tall2> b1", shape(*chapter_));
  ASSERT_NO_FATAL_FAILURE(alone("<ul>"));
  ASSERT_EQ("* <tall>", joined(shown_));
  EXPECT_EQ(0, turn(kBack));
}

// The next item's marker stands alone too, on the page of the first one's offset. Taken for the first one, it would
// lead past the picture, and no turn on would show that.
TEST_F(PreviewTurn, BackToTheMarkerThatEndsThePageOfTheTextBefore) {
  ASSERT_NO_FATAL_FAILURE(open(lines("l", 1, 9) + "<ul><li>" + picture("full") +
                               "</li><li>i1</li></ul><p>m1</p><ul><li>" + picture("full") + "</li></ul><p>b1</p>"));
  ASSERT_EQ(words("l", 1, 9) + " * | <full> | * i1 m1 * | <full> | b1", shape(*chapter_));
  ASSERT_NO_FATAL_FAILURE(alone("<ul>"));
  ASSERT_EQ("*", joined(shown_));
  EXPECT_EQ(0, turn(kBack));
  EXPECT_EQ(1, turn(kOn));

  // Where that page ends with something else, the marker is after it, and what is between the two is not passed over.
  ASSERT_NO_FATAL_FAILURE(
      open(lines("l", 1, 9) + picture("tall") + "<ul><li>" + picture("full") + "</li></ul><p>b1</p>"));
  ASSERT_EQ(words("l", 1, 9) + " | <tall> * | <full> | b1", shape(*chapter_));
  ASSERT_NO_FATAL_FAILURE(alone("<ul>"));
  ASSERT_EQ("*", joined(shown_));
  EXPECT_EQ(1, turn(kBack));
}

// The chapter ends on the page, with no text on it: its first marker is like the second, which the chapter's page with
// the same pictures has.
TEST_F(PreviewTurn, BackFromTheChaptersLastPageWithoutText) {
  ASSERT_NO_FATAL_FAILURE(open(lines("l", 1, 9) + "<ul><li>" + picture("a") + "</li><li>" + picture("b") + "</li></ul>",
                               {png("a", 100, 96), png("b", 100, 96)}));
  ASSERT_EQ(words("l", 1, 9) + " * | <a> * <b>", shape(*chapter_));
  ASSERT_NO_FATAL_FAILURE(alone("<ul>"));
  ASSERT_EQ("* <a> * <b>", joined(shown_));
  ASSERT_EQ(UINT32_MAX, place_.end);
  EXPECT_EQ(0, turn(kBack));

  // With text on it, the page is known by that as any other.
  ASSERT_NO_FATAL_FAILURE(open(lines("l", 1, 10) + picture("full") + "<p>b1</p>"));
  ASSERT_NO_FATAL_FAILURE(alone("<p>b1</p>"));
  ASSERT_EQ(UINT32_MAX, place_.end);
  EXPECT_EQ(1, turn(kBack));
}

// A page with text is not looked for there first: the line it starts with ends that page too, before the picture.
TEST_F(PreviewTurn, BackToThePictureBetweenTwoLinesAlike) {
  ASSERT_NO_FATAL_FAILURE(open(lines("l", 1, 9) + "<p>x1</p>" + picture("half") + "<p>x1</p><p>b1</p>"));
  ASSERT_EQ(words("l", 1, 9) + " x1 | <half> x1 b1", shape(*chapter_));
  ASSERT_NO_FATAL_FAILURE(alone("<p>x1</p><p>b1</p>"));
  ASSERT_EQ("x1 b1", joined(shown_));
  EXPECT_EQ(1, turn(kBack));
}

// The fourth page of pictures and the marker's are not looked on, and the marker on the page of its offset is another
// one, past a picture.
TEST_F(PreviewTurn, BackOverMoreThanThreePagesOfPictures) {
  const std::string full = picture("full");
  const std::string item = "<ul><li>" + full + "</li></ul>";
  ASSERT_NO_FATAL_FAILURE(
      open(lines("l", 1, 9) + full + full + full + picture("tall") + item + "<p>b1</p>" + item + "<p>c1</p>"));
  ASSERT_EQ(words("l", 1, 9) + " | <full> | <full> | <full> | <tall> * | <full> | b1 * | <full> | c1",
            shape(*chapter_));
  ASSERT_NO_FATAL_FAILURE(alone("<ul>"));
  ASSERT_EQ("*", joined(shown_));
  EXPECT_EQ(0, turn(kBack));

  // A page with text is known by it.
  ASSERT_NO_FATAL_FAILURE(open(lines("l", 1, 10) + full + full + full + full + "<p>b1</p>"));
  ASSERT_EQ(words("l", 1, 10) + " | <full> | <full> | <full> | <full> | b1", shape(*chapter_));
  ASSERT_NO_FATAL_FAILURE(alone("<p>b1</p>"));
  ASSERT_EQ("b1", joined(shown_));
  EXPECT_EQ(4, turn(kBack));
}

// --- no page read, the target's other ways -----------------------------------------------------

// A page that cannot be loaded is not known to have the element, nor is one after it: some is shown again, and nothing
// passed over that a turn on would not show.
TEST_F(PreviewTurn, ShowsSomeAgainWherePagesCannotBeRead) {
  ASSERT_NO_FATAL_FAILURE(
      open(lines("l", 1, 9) + picture("tall") + "<ul><li>" + picture("full") + "</li></ul><p>b1</p>"));
  ASSERT_EQ(words("l", 1, 9) + " | <tall> * | <full> | b1", shape(*chapter_));
  ASSERT_NO_FATAL_FAILURE(alone("<ul>"));
  ASSERT_EQ("*", joined(shown_));
  const auto on = turnTo(kOn);
  const auto back = turnTo(kBack);
  EXPECT_EQ(2, on.pageIn(*chapter_));
  EXPECT_EQ(1, back.pageIn(*chapter_));
  {
    const HostFreeHeap tight(20 * 1024);
    EXPECT_EQ(0, on.pageIn(*chapter_));
    EXPECT_EQ(0, back.pageIn(*chapter_));
    EXPECT_EQ(0, turn(kOn));  // nor the page laid out alone itself
    EXPECT_EQ(0, turn(kBack));
  }
  {
    const HostLargestFreeBlock pieces(2 * 1024);
    EXPECT_EQ(0, on.pageIn(*chapter_));
    EXPECT_EQ(0, back.pageIn(*chapter_));
  }
  EXPECT_EQ(2, on.pageIn(*chapter_));

  // A page with text is on the page of its offset, whatever is read.
  ASSERT_NO_FATAL_FAILURE(open(lines("l", 1, 10) + picture("full") + "<p>b1</p>"));
  ASSERT_EQ(words("l", 1, 10) + " | <full> | b1", shape(*chapter_));
  ASSERT_NO_FATAL_FAILURE(alone("<p>b1</p>"));
  EXPECT_EQ(1, turn(kBack));
  const HostFreeHeap tight(20 * 1024);
  EXPECT_EQ(2, turn(kBack));
}

TEST_F(PreviewTurn, ResolvesInTheChapterLaidOut) {
  ASSERT_NO_FATAL_FAILURE(open(lines("l", 1, 9) + "<ul><li>" + picture("full") + "</li></ul><p>b1</p>"));
  ASSERT_NO_FATAL_FAILURE(alone("<ul>"));
  turnTo(kOn).resolveInto(*chapter_, 0);
  EXPECT_EQ(1, chapter_->currentPage);

  // Back from the chapter's first element: out of the chapter, whose first page it is until then.
  ASSERT_NO_FATAL_FAILURE(open("<table>" + row("t1") + "</table><p>b1</p>"));
  ASSERT_NO_FATAL_FAILURE(alone("<table>", Starts::Table));
  const auto target = turnTo(kBack);
  EXPECT_EQ(-1, target.pageIn(*chapter_));
  target.resolveInto(*chapter_, 0);
  EXPECT_EQ(0, chapter_->currentPage);
}

// The reader waits for the page in a chapter being laid out, and must not be moved once it is.
TEST_F(PreviewTurn, ALiveBuildAnswersAsTheFinishedChapterWill) {
  ASSERT_NO_FATAL_FAILURE(open(lines("l", 1, 9) + "<ul><li>" + picture("tall") + "</li><li>" + picture("tall2") +
                               "</li></ul>" + lines("b", 1, 80)));
  ASSERT_NO_FATAL_FAILURE(alone("<ul>"));
  const EpubNavigationTarget targets[] = {turnTo(kOn), turnTo(kBack)};
  chapter_.reset();

  Section live(epub_, 0, renderer_);
  std::optional<int> answered[2];
  auto step = Section::BuildStep::More;
  {
    const host_clock::Ticking tick(1);  // or the budget never runs out, and there is no mid-build to ask in
    for (int i = 0; i < 200000 && step != Section::BuildStep::Done && step != Section::BuildStep::Failed; ++i) {
      step = live.stepSectionBuild(layout_, /*budgetMs=*/1);
      for (int way = 0; way < 2; ++way) {
        if (!answered[way] && live.hasActiveBuild()) answered[way] = targets[way].pageIn(live);
      }
    }
  }
  ASSERT_EQ(Section::BuildStep::Done, step);
  ASSERT_TRUE(live.loadSectionFile(layout_));
  for (int way = 0; way < 2; ++way) {
    EXPECT_TRUE(answered[way]) << "must be known before the build ends";
    EXPECT_EQ(answered[way], targets[way].pageIn(live));
  }
  EXPECT_EQ(1, answered[0]);
  EXPECT_EQ(0, answered[1]);
}

// What the book's record names while the chapter is not laid out that far.
TEST(PreviewTurnTarget, AwaitsTheTextBeforeWhatIsNone) {
  auto target = EpubNavigationTarget::makeVisibleOffset(100, 7);
  target.cachedSpineIdx = 3;
  target.cachedPageCount = 20;
  const auto awaited = target.awaitedText(3);
  ASSERT_TRUE(awaited);
  EXPECT_EQ(100u, awaited->offset);  // the chapter's text comes next
  EXPECT_EQ(7, awaited->page);
  EXPECT_EQ(20, awaited->pageCount);
  target.turn = EpubNavigationTarget::Turn::Forward;
  EXPECT_EQ(99u, target.awaitedText(3)->offset);
  target.turn = EpubNavigationTarget::Turn::Back;
  EXPECT_EQ(100u, target.awaitedText(3)->offset);
  target.visibleOffset = 0;
  target.turn = EpubNavigationTarget::Turn::Forward;
  EXPECT_EQ(0u, target.awaitedText(3)->offset);
}

// --- the elements themselves -------------------------------------------------------------------

TEST_F(PreviewTurn, TellsElementsByWhatTheyHold) {
  const auto look = [&](const std::string& body, const PageElementKey& key = {}) {
    open(body);
    const auto page = chapter_->pageCount > 0 ? pageOf(*chapter_, 0) : nullptr;
    EXPECT_TRUE(page) << body;
    const Page none;
    return PageLook(page ? *page : none, key);
  };
  const PageLook text = look("<p>ab c</p><hr/><p>a bc</p>");
  EXPECT_EQ(TAG_PageLine, text.first.kind);
  EXPECT_EQ(TAG_PageLine, text.last.kind);
  EXPECT_FALSE(text.first == text.last) << "the words, not the letters";
  EXPECT_FALSE(text.found) << "none was asked for";
  // In another place of another page, and behind a frame, which is no element of its own.
  const PageLook framed =
      look("<div style=\"border: 2px solid #000\"><p>ab c</p></div><p>a bc</p><p>ab c</p>", text.first);
  ASSERT_EQ(TAG_PageBox, pageOf(*chapter_, 0)->elements.front()->getTag());
  EXPECT_EQ(text.first, framed.first);
  EXPECT_EQ(text.first, framed.last);
  ASSERT_TRUE(framed.found);
  EXPECT_TRUE(framed.found->first);
  EXPECT_FALSE(framed.found->last) << "the first one counts";
  const PageLook end = look("<p>x</p><p>ab c</p>", text.first);
  ASSERT_TRUE(end.found);
  EXPECT_FALSE(end.found->first);
  EXPECT_TRUE(end.found->last);
  EXPECT_FALSE(look("<p>ab d</p>", text.first).found);

  // Pictures by their file, rows of a table by all that is in them.
  const PageLook images = look(picture("half") + picture("orn"));
  EXPECT_EQ(TAG_PageImage, images.first.kind);
  EXPECT_FALSE(images.first == images.last);
  // The second row twice, in a table of two and in one of its own.
  const std::string second = "<tr><td>t</td><td>" + image("orn") + "</td></tr>";
  const PageLook rows =
      look("<table><tr><td>t</td><td>" + image("r1") + "</td></tr>" + second + "</table><table>" + second + "</table>");
  EXPECT_EQ(TAG_PageTable, rows.first.kind);
  EXPECT_FALSE(rows.first == rows.last);
  const PageLook again(*pageOf(*chapter_, 0), rows.last);
  ASSERT_TRUE(again.found);
  EXPECT_FALSE(again.found->first);
  EXPECT_FALSE(again.found->last) << "the first table's, not the second's";
}

TEST(PageElementKeys, LooksNoFurtherThanAPageItCannotRead) {
  const auto withRule = [] {
    auto page = std::make_unique<Page>();
    page->elements.push_back(std::make_unique<PageHR>(0, 0, 10));
    return page;
  };
  const PageElementKey rule = PageLook(*withRule()).first;
  ASSERT_EQ(TAG_PageHR, rule.kind);
  LayoutPreviewPages::Pages pages;
  for (const int page : {2, 3, 1}) pages.add(page);
  std::vector<int> loaded;
  const auto found = findElement(rule, pages, [&](const int page) {
    loaded.push_back(page);
    return page == 3 ? withRule() : std::make_unique<Page>();
  });
  ASSERT_TRUE(found);
  EXPECT_EQ(3, found->page);
  EXPECT_EQ(std::vector<int>({2, 3}), loaded);
  loaded.clear();
  EXPECT_FALSE(findElement(rule, pages, [&](const int page) {
    loaded.push_back(page);
    return page == 2 ? nullptr : withRule();
  }));
  EXPECT_EQ(std::vector<int>({2}), loaded);
  loaded.clear();
  EXPECT_FALSE(findElement(PageElementKey(), pages, [&](const int page) {
    loaded.push_back(page);
    return withRule();
  }));
  EXPECT_TRUE(loaded.empty());
}

// --- any chapter -------------------------------------------------------------------------------

namespace {

struct AnyChapter {
  std::string name;
  std::string body;
};

// Runs of one to eight lines with something between them, so that it stands at many heights of a page, and at the
// chapter's start. Left out is what a turn back is known to pass over (docs/design/layout-preview.md): the same picture
// twice with no text between, and one that starts a line inside a paragraph.
std::vector<AnyChapter> anyChapters(std::vector<SyntheticFile>& files) {
  constexpr int kUnits = 8;
  struct Kind {
    const char* name;
    std::string (*between)(const std::string& unit);
  };
  using Unit = const std::string&;
  const Kind kinds[] = {
      {"text", [](Unit u) { return "<p>" + words("t" + u + "x", 1, 40) + "</p>"; }},
      {"a page's picture", [](Unit u) { return picture("f" + u); }},
      {"a small picture", [](Unit u) { return picture("a" + u); }},
      {"an item with a page's picture",
       [](Unit u) { return "<ul><li>" + picture("f" + u) + "</li><li>i" + u + "</li></ul>"; }},
      {"items with small pictures",
       [](Unit u) { return "<ul><li>" + picture("a" + u) + "</li><li>" + picture("b" + u) + "</li></ul>"; }},
      {"an item in an item", [](Unit u) { return "<ul><li><ul><li>i" + u + "</li></ul></li></ul>"; }},
      {"a picture's name", [](Unit u) { return named("n" + u); }},
      {"a picture's long name", [](Unit u) { return named(words("n" + u + "x", 1, 40)); }},
      {"a rule", [](Unit) { return std::string("<hr/>"); }},
      {"a rule between pictures", [](Unit u) { return picture("a" + u) + "<hr/>" + picture("b" + u); }},
      {"two pages of pictures", [](Unit u) { return picture("f" + u) + picture("g" + u); }},
      {"two small pictures", [](Unit u) { return picture("a" + u) + picture("b" + u); }},
      {"an ornament twice", [](Unit u) { return picture("orn") + "<p>m" + u + "</p>" + picture("orn"); }},
      {"a table of pictures",
       [](Unit u) { return "<table>" + row(image("r" + u)) + row(image("s" + u)) + row(image("t" + u)) + "</table>"; }},
      {"a table of pictures and text",
       [](Unit u) {
         const auto both = [](const std::string& name) {
           return "<tr><td>" + image(name) + "</td><td>w" + name + "</td></tr>";
         };
         return "<table>" + both("r" + u) + both("s" + u) + both("t" + u) + "</table>";
       }},
      {"a picture in its text's paragraph",
       [](Unit u) { return "<p>" + image("a" + u) + words("t" + u + "x", 1, 20) + "</p>"; }},
      {"a picture's name in its text's paragraph",
       [](Unit u) {
         return "<p>" + words("t" + u + "x", 1, 20) + " " + missing("n" + u) + " " + words("s" + u + "x", 1, 20) +
                "</p>";
       }},
      {"a picture's name before its paragraph's text",
       [](Unit u) { return "<p>" + missing("n" + u) + " " + words("s" + u + "x", 1, 20) + "</p>"; }},
      {"a picture's long name in its text's paragraph",
       [](Unit u) {
         return "<p>" + words("t" + u + "x", 1, 20) + " " + missing(words("n" + u + "x", 1, 40)) + " " +
                words("s" + u + "x", 1, 20) + "</p>";
       }},
  };
  files = {png("orn", 100, 60)};
  for (int i = 0; i <= kUnits; ++i) {
    const std::string unit = std::to_string(i);
    for (const char* name : {"a", "b"}) files.push_back(png(name + unit, 100, 96));
    for (const char* name : {"f", "g"}) files.push_back(png(name + unit, 300, 240));
    for (const char* name : {"r", "s", "t"}) files.push_back(png(name + unit, 70, 70));
  }
  std::vector<AnyChapter> chapters;
  for (const Kind& kind : kinds) {
    std::string body = kind.between("0");
    for (int i = 1; i <= kUnits; ++i) {
      const std::string unit = std::to_string(i);
      body += lines("l" + unit + "x", 1, i) + kind.between(unit);
    }
    body += lines("e", 1, 3);
    chapters.push_back({kind.name, std::move(body)});
  }
  return chapters;
}

}  // namespace

TEST_F(PreviewTurn, PassesNothingOverInAnyChapter) {
  std::vector<SyntheticFile> files;
  const auto chapters = anyChapters(files);
  Walked all;
  for (const AnyChapter& chapter : chapters) {
    for (const bool wider : {false, true}) {
      SCOPED_TRACE(chapter.name + (wider ? ", laid out wider" : ", laid out narrower"));
      const Section::BuildParams wide = params();
      const Section::BuildParams narrow = params(260, 110);
      ASSERT_NO_FATAL_FAILURE(walk(chapter.body, files, wider ? narrow : wide, wider ? wide : narrow, all));
    }
  }
  EXPECT_EQ(2 * static_cast<int>(chapters.size()), all.books);
  EXPECT_GT(all.pages, 200);
  EXPECT_GT(all.onByElement, 30);
  EXPECT_GT(all.backByElement, 50);
  EXPECT_GT(all.whileBuilding, 200);
}

// The same for a turn off a page of the chapter laid out whole, into another layout of it: what a second try has made
// behind the page (SecondTry). That one differs by what the first had no memory for; two layouts of other widths differ
// at every page.
TEST_F(PreviewTurn, FromOneLayoutIntoAnotherPassesNothingOver) {
  std::vector<SyntheticFile> files;
  const auto chapters = anyChapters(files);
  Walked all;
  for (const AnyChapter& chapter : chapters) {
    for (const bool wider : {false, true}) {
      SCOPED_TRACE(chapter.name + (wider ? ", laid out wider" : ", laid out narrower"));
      const Section::BuildParams wide = params();
      const Section::BuildParams narrow = params(260, 110);
      ASSERT_NO_FATAL_FAILURE(walkPages(chapter.body, files, wider ? narrow : wide, wider ? wide : narrow, all));
    }
  }
  EXPECT_EQ(2 * static_cast<int>(chapters.size()), all.books);
  EXPECT_GT(all.pages, 200);
  EXPECT_GT(all.onByElement, 30);
  EXPECT_GT(all.backByElement, 50);
}

// The page ends with text and a picture comes next, which has no place in the text of its own. The last line is broken
// otherwise in the other layout, so it is not found there; the page it is on ends with text too, and all of it was
// read.
TEST_F(PreviewTurn, FromTextIntoAnotherLayoutGoesStraightToThePicture) {
  std::vector<SyntheticFile> files;
  std::string body;
  for (int i = 1; i <= 6; ++i) {
    const std::string unit = std::to_string(i);
    files.push_back(png("f" + unit, 300, 240));
    body += "<p>" + words("word" + unit + "x", 1, 11 + 7 * i) + "</p>" + picture("f" + unit);
  }
  body += "<p>" + words("end", 1, 20) + "</p>";
  for (const bool wider : {false, true}) {
    SCOPED_TRACE(wider ? "laid out wider" : "laid out narrower");
    Walked all;
    const Section::BuildParams wide = params();
    const Section::BuildParams narrow = params(260, 110);
    ASSERT_NO_FATAL_FAILURE(walkPages(body, files, wider ? narrow : wide, wider ? wide : narrow, all));
    EXPECT_GE(all.onByElement, 6);
    EXPECT_TRUE(all.again.empty()) << ::testing::PrintToString(all.again);
  }
}
