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

// Two one-line paragraphs a page. The page a number is noted for is the one reached when its mark is read, before the
// line it stands on is placed: one that begins a page counts for the page before. So the first page has 1 to 3, the
// next 4 and 5, and the last 1000 alone.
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
  EXPECT_EQ(marked.front(), "(1/3)");
  EXPECT_EQ(marked.back(), "(1000)");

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
  for (const auto& [label, bar] : {std::pair<int, const char*>{1, "(1/3)"}, {kPrinted, "(1000)"}}) {
    const auto page = pageOf(label);
    ASSERT_TRUE(page.has_value()) << label;
    EXPECT_EQ(section.getPrintedPageLabelForPage(*page).value_or("none"), bar);
  }
  // The first of the two places, and the bar names the number at both.
  EXPECT_EQ(epub->findPrintedPageByLabel(kStandsTwice)->anchor, idOf(kStandsTwice));
  EXPECT_EQ(section.getPrintedPageLabelForPage(*pageOf(kStandsTwice)).value_or("none"), "(6/7)");
  const auto second = section.getPageForAnchor(idOf(kItsSecondPlace));
  ASSERT_TRUE(second.has_value());
  EXPECT_EQ(section.getPrintedPageLabelForPage(*second).value_or("none"), "(7/901)");
  EXPECT_EQ(section.getNearestPrintedPageLabelAtOrBefore(*second).value_or("none"), "901");
  EXPECT_FALSE(epub->findPrintedPageByLabel(kItsSecondPlace).has_value());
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
  EXPECT_EQ(section.getPrintedPageLabelForPage(100).value_or("none"), "(202/203)");

  // The page on screen and the one drawn ahead, by turns.
  EXPECT_EQ(section.getPrintedPageLabelForPage(101).value_or("none"), "(204/205)");
  const size_t opens = HalFile::opens;
  for (int i = 0; i < 5; ++i) {
    EXPECT_EQ(section.getPrintedPageLabelForPage(100).value_or("none"), "(202/203)");
    EXPECT_EQ(section.getNearestPrintedPageLabelAtOrBefore(101).value_or("none"), "205");
  }
  EXPECT_EQ(HalFile::opens, opens);
}

TEST_F(PrintedPagesTest, AChapterWithoutLabelsIsNotAskedForThem) {
  const auto epub = syntheticBook(work, 0, bodyOf(Marks::None));
  Section section(epub, 0, renderer);
  ASSERT_TRUE(section.createSectionFile(shortPages(), {}, /*skipEviction=*/true));
  EXPECT_FALSE(fs::exists(Epub::spineCacheDir(epub->getCachePath(), 0) + "/labels_0.tmp"));
  ASSERT_TRUE(section.loadSectionFile(shortPages()));
  const size_t opens = HalFile::opens;
  EXPECT_FALSE(section.getPrintedPageLabelForPage(100).has_value());
  EXPECT_FALSE(section.getNearestPrintedPageLabelAtOrBefore(100).has_value());
  EXPECT_EQ(HalFile::opens, opens);
}

TEST_F(PrintedPagesTest, LabelsTheCardDoesNotTakeAreLostNotTheChapter) {
  const auto epub = syntheticBook(work, 0, bodyOf(Marks::Named));
  // A folder where their file goes: it does not open.
  fs::create_directories(Epub::spineCacheDir(epub->getCachePath(), 0) + "/labels_0.tmp");
  Section section(epub, 0, renderer);
  ASSERT_TRUE(section.createSectionFile(shortPages(), {}, /*skipEviction=*/true));
  EXPECT_EQ(section.pageCount, kPrinted / 2);
  ASSERT_TRUE(section.loadSectionFile(shortPages()));
  EXPECT_TRUE(section.isSimplified());
  EXPECT_FALSE(section.isTruncatedCache());
  EXPECT_FALSE(section.getNearestPrintedPageLabelAtOrBefore(section.pageCount - 1).has_value());
}

TEST_F(PrintedPagesTest, ABuildLeavesNoFileOfLabelsBehind) {
  const auto epub = syntheticBook(work, 0, bodyOf(Marks::Named));
  const std::string spill = Epub::spineCacheDir(epub->getCachePath(), 0) + "/labels_0.tmp";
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
  EXPECT_EQ(bars(epub), (std::vector<std::string>{"(1/3)", "3"}));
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
