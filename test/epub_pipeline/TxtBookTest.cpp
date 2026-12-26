// A plain text file opened as a book: its index from the scan, its chapters from ranges of it, and never an archive.
#include <Arduino.h>
#include <HalStorage.h>
#include <ZipFile.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "Epub.h"
#include "Epub/BookSearch.h"
#include "Epub/Section.h"
#include "Epub/TextBook.h"
#include "GfxRenderer.h"
#include "LogObserver.h"

namespace fs = std::filesystem;

namespace {

class StringPrint final : public Print {
 public:
  size_t write(const uint8_t byte) override { return write(&byte, 1); }
  size_t write(const uint8_t* data, const size_t size) override {
    text.append(reinterpret_cast<const char*>(data), size);
    if (text.size() >= stopAt) stop = true;
    return size;
  }
  std::string text;
  size_t stopAt = SIZE_MAX;
  bool stop = false;
};

std::string repeat(const std::string& text, const int times) {
  std::string out;
  for (int i = 0; i < times; ++i) out += text;
  return out;
}

int g_zipLines = 0;
void countZipLines(const char*, const char* tag, const char*) {
  if (std::strcmp(tag, "ZIP") == 0) g_zipLines++;
}

struct TxtBookTest : testing::Test {
  fs::path work;
  std::string path;

  void SetUp() override {
    work = fs::temp_directory_path() / ("txt_book_" + std::to_string(getpid()) + "_" +
                                        testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work / "cache");
    path = (work / "Rain.txt").generic_string();  // the title is what follows the last slash
    g_zipLines = 0;
    setLogObserver(countZipLines);
  }
  void TearDown() override {
    setLogObserver(nullptr);
    EXPECT_EQ(g_zipLines, 0) << "a TXT was opened as an archive";
    fs::remove_all(work);
  }

  void write(const std::string& text) const { std::ofstream(path, std::ios::binary) << text; }
  [[nodiscard]] Epub book() const { return Epub(path, (work / "cache").string()); }
};

std::vector<std::string> titles(const Epub& epub) {
  std::vector<std::string> out;
  for (int i = 0; i < epub.getTocItemsCount(); ++i) {
    const auto entry = epub.getTocItem(i);
    out.push_back(std::to_string(entry.level) + " " + entry.title + " @" + std::to_string(entry.spineIndex));
  }
  return out;
}

using Titles = std::vector<std::string>;

TEST(TxtHref, SaysItsRange) {
  for (const txt_source::Range range : {txt_source::Range{0, 0, 0}, {12, 4096, 1}, {1, UINT32_MAX, 0}}) {
    txt_source::Range back;
    ASSERT_TRUE(txt_source::parseHref(txt_source::hrefOf("txt", range), back));
    EXPECT_EQ(back.begin, range.begin);
    EXPECT_EQ(back.end, range.end);
    EXPECT_EQ(back.state, range.state);
  }
  txt_source::Range out;
  for (const char* href : {"", "txt/", "txt/.html", "txt/1-.html", "txt/-2.html", "txt/9-2.html", "txt/1-2x.html",
                           "txt/1-99999999999.html", "txt/1-4294967296.html", "txt/1-2hh.html", "txt/+1-2.html",
                           "OEBPS/1-2.html", "txt/1-2.xhtml", "txt.html"}) {
    EXPECT_FALSE(txt_source::parseHref(href, out)) << href;
  }
}

TEST(TxtSync, OnlyAnArchiveHasSyncPositions) {
  EXPECT_FALSE(Epub("/a/b.txt", "/.crosspoint").hasSyncPositions());
  EXPECT_TRUE(Epub("/a/b.epub", "/.crosspoint").hasSyncPositions());
}

TEST_F(TxtBookTest, ItsHeadingsAreItsContents) {
  const std::string text = "書序\n第一卷 山\n第一章 雨\n雨下了。\n第二章 雪\n雪下了。\n";
  write(text);
  Epub epub = book();
  ASSERT_TRUE(epub.load(true, false));
  EXPECT_EQ(epub.format(), BookFormat::Txt);
  EXPECT_EQ(epub.getTitle(), "Rain");
  EXPECT_EQ(epub.getLanguage(), "zh-Hant");
  EXPECT_EQ(epub.getSpineItemsCount(), 4);
  EXPECT_EQ(titles(epub), (Titles{"1 第一卷 山 @1", "2 第一章 雨 @2", "2 第二章 雪 @3"}));
  EXPECT_EQ(epub.getBookSize(), text.size() - 1);  // up to the last character
  EXPECT_EQ(epub.getTocIndexForSpineIndex(3), 2);
}

TEST_F(TxtBookTest, WithoutHeadingsTheBookIsOneChapter) {
  write(repeat("Rain fell on the town.\n", 10000));
  Epub epub = book();
  ASSERT_TRUE(epub.load(true, false));
  EXPECT_GT(epub.getSpineItemsCount(), 2);
  EXPECT_EQ(titles(epub), Titles{"1 Rain @0"});
}

// Eight spines or more under one entry are no list to go by: with the reader's setting for that, each is one.
TEST_F(TxtBookTest, ALongTextWithoutHeadingsListsItsSections) {
  const std::string line = "雨下了一夜，路上沒有人。\n";
  write(repeat(line, static_cast<int>(9 * 65536 / line.size())));
  Epub epub = book();
  ASSERT_TRUE(epub.load());
  ASSERT_GE(epub.getSpineItemsCount(), 8);
  EXPECT_EQ(epub.getTocItemsCount(), 1);
  epub.setSyntheticTocFallbackEnabled(true);
  ASSERT_EQ(epub.getTocItemsCount(), epub.getSpineItemsCount());
  EXPECT_EQ(epub.getTocItem(3).spineIndex, 3);
}

TEST_F(TxtBookTest, AnEmptyFileIsAnEmptyChapter) {
  write("");
  Epub epub = book();
  ASSERT_TRUE(epub.load(true, false));
  EXPECT_EQ(epub.getSpineItemsCount(), 1);
  StringPrint html;
  EXPECT_TRUE(epub.readSpineItemToStream(0, html));
  EXPECT_NE(html.text.find("<body>\n</body>"), std::string::npos);
}

TEST_F(TxtBookTest, AChapterIsReadAsHtml) {
  write("序\n雨。\n第一章 雪\n雪 & 雨。\n");
  Epub epub = book();
  ASSERT_TRUE(epub.load(true, false));
  ASSERT_EQ(epub.getSpineItemsCount(), 2);
  StringPrint byIndex, byHref;
  EXPECT_TRUE(epub.readSpineItemToStream(1, byIndex));
  EXPECT_TRUE(epub.readItemContentsToStream(epub.getSpineItem(1).href, byHref, 1024));
  EXPECT_EQ(byIndex.text, byHref.text);
  EXPECT_NE(byIndex.text.find("<h2>第一章 雪</h2>\n<p>雪 &amp; 雨。</p>"), std::string::npos) << byIndex.text;
  size_t size = 0;
  EXPECT_TRUE(epub.getSpineItemInflatedSize(1, &size));
  EXPECT_GT(size, 0U);
  EXPECT_EQ(epub.bytesToInflate(1), 0U) << "a TXT is not compressed";
  EXPECT_FALSE(epub.readItemContentsToStream("OEBPS/other.html", byHref, 1024));
  EXPECT_FALSE(epub.isCarriedSpine(0));
}

TEST_F(TxtBookTest, AReadStopsWhenAskedTo) {
  write(repeat("Rain fell on the town.\n", 2500));
  Epub epub = book();
  ASSERT_TRUE(epub.load(true, false));
  StringPrint html;
  html.stopAt = 4096;
  EXPECT_TRUE(epub.readItemContentsToStream(epub.getSpineItem(0).href, html, 1024, &html.stop));
  EXPECT_LT(html.text.size(), 20000U);
}

// The paragraph shape is known only when the whole file is read, and is kept with the cache.
TEST_F(TxtBookTest, AReopenedBookNeedsNoScan) {
  write(repeat("The rain fell all that night on the roofs of the little town by the sea,\n", 40));
  {
    Epub first = book();
    EXPECT_TRUE(first.needsFirstOpenIndexing());
    ASSERT_TRUE(first.load(true, false));
    fs::create_directories(first.getCachePath() + "/spines/0");
    std::ofstream(first.getCachePath() + "/spines/0/kept.bin") << "x";
  }
  Epub again = book();
  EXPECT_FALSE(again.needsFirstOpenIndexing());
  ASSERT_TRUE(again.load(false, false));
  EXPECT_TRUE(fs::exists(again.getCachePath() + "/spines/0/kept.bin"));
  StringPrint html;
  EXPECT_TRUE(again.readSpineItemToStream(0, html));
  EXPECT_NE(html.text.find("the sea,\nThe rain"), std::string::npos) << "the lines are no longer joined";
}

TEST_F(TxtBookTest, OneFailedReadOfTheRecordKeepsTheCache) {
  write("第一章 雨\n雨。\n");
  {
    Epub first = book();
    ASSERT_TRUE(first.load(true, false));
  }
  Epub again = book();
  TextBook record(*TextFormat::of(BookFormat::Txt), path, again.getCachePath());
  HalFile::failOneReadFrom = 0;
  EXPECT_TRUE(record.cacheIsCurrent());
  EXPECT_EQ(HalFile::failOneReadFrom, -1) << "the failing read happened";
  HalFile::failOneReadFrom = -1;
}

TEST_F(TxtBookTest, AnotherFileOnThePathIsIndexedAnew) {
  write("第一章 雨\n雨。\n");
  std::string cache;
  {
    Epub first = book();
    ASSERT_TRUE(first.load(true, false));
    cache = first.getCachePath();
    std::ofstream(cache + "/progress.bin") << "123456789";
  }
  write("第一章 雪\n雪。\n第二章 風\n風。\n");
  Epub again = book();
  EXPECT_TRUE(again.needsFirstOpenIndexing());
  ASSERT_TRUE(again.load(true, false));
  EXPECT_EQ(again.getTocItemsCount(), 2);
  EXPECT_TRUE(fs::exists(cache + "/progress.bin"));
}

TEST_F(TxtBookTest, AFileInAnotherEncodingIsRefused) {
  std::string gbk;
  for (int i = 0; i < 3000; ++i) gbk += "\xD3\xEA\xCF\xC2\xC1\xCB\xA1\xA3";
  std::string utf16;
  for (const char c : repeat("Rain fell on the town.\n", 200)) utf16 += std::string{c, '\0'};
  for (const std::string& text : {gbk, utf16, "\xFF\xFE" + utf16}) {
    write(text);
    Epub epub = book();
    EXPECT_FALSE(epub.load(true, false));
    EXPECT_TRUE(epub.txtBook()->refused());
    EXPECT_FALSE(fs::exists(epub.getCachePath() + "/book.bin"));
  }
  // Found only past the first 64 KB.
  write(repeat("Rain fell on the town.\n", 4000) + repeat(gbk, 20));
  Epub late = book();
  EXPECT_FALSE(late.load(true, false));
  EXPECT_TRUE(late.txtBook()->refused());
  EXPECT_FALSE(fs::exists(late.getCachePath() + "/book.bin"));
  EXPECT_FALSE(fs::exists(late.getCachePath() + "/toc.txt.tmp"));
}

// The first 64 KB decide: the text after them would make up for the bad bytes.
TEST_F(TxtBookTest, AnotherEncodingIsRefusedWithoutReadingItAll) {
  write(repeat("\xD3\xEA\xCF\xC2\xC1\xCB\xA1\xA3", 8192) + repeat("Rain fell on the town.\n", 40000));
  Epub epub = book();
  EXPECT_FALSE(epub.load(true, false));
  EXPECT_TRUE(epub.txtBook()->refused());
  EXPECT_FALSE(fs::exists(epub.getCachePath() + "/book.bin"));
  EXPECT_FALSE(fs::exists(epub.getCachePath() + "/toc.txt.tmp"));
}

// A download that broke off, padded to its full length. Both where the first 64 KB are asked and at the end.
TEST_F(TxtBookTest, ATextPaddedWithNulsOpens) {
  const std::string rain = repeat("Rain fell on the town.\n", 200);
  for (const size_t padding : {size_t{3000}, size_t{300000}}) {
    write(rain + std::string(padding, '\0'));
    Epub epub = book();
    ASSERT_TRUE(epub.load(true, false)) << padding;
    EXPECT_EQ(epub.getSpineItemsCount(), 1);
  }
  write(std::string(300000, '\0'));
  Epub nothing = book();
  EXPECT_FALSE(nothing.load(true, false));
  EXPECT_TRUE(nothing.txtBook()->refused());
}

// However long the padding is: at 64 KB and at the end the bad bytes are measured against the text alone.
TEST_F(TxtBookTest, AnotherEncodingPaddedWithNulsIsRefused) {
  const std::string gbk = repeat("\xD3\xEA\xCF\xC2\xC1\xCB\xA1\xA3", 2500);
  std::string utf16;
  for (const char c : repeat("Rain fell on the town.\n", 13)) utf16 += std::string{c, '\0'};
  for (const std::string& text : {gbk, utf16}) {
    for (const size_t padding : {size_t{30000}, size_t{44000}, size_t{200000}}) {
      write(text + std::string(padding, '\0'));
      Epub epub = book();
      EXPECT_FALSE(epub.load(true, false)) << text.size() << " and " << padding;
      EXPECT_TRUE(epub.txtBook()->refused());
    }
  }
}

TEST_F(TxtBookTest, AFewLostAccentsAreNoOtherEncoding) {
  write(repeat("La pluie tombait sur la ville, \xE0 l'\xE9glise et au caf\xE9.\n", 300));
  Epub epub = book();
  EXPECT_TRUE(epub.load(true, false));
}

// The number of spine items is capped for the heap. What follows the last one belongs to it.
TEST_F(TxtBookTest, MoreHeadingsThanSpineItems) {
  write(repeat("第一章\n雨\n", 8100));
  Epub epub = book();
  ASSERT_TRUE(epub.load(true, false));
  ASSERT_EQ(epub.getSpineItemsCount(), 8000);
  EXPECT_EQ(epub.getTocItem(7999).spineIndex, 7999);
  txt_source::Range last;
  ASSERT_TRUE(txt_source::parseHref(epub.getSpineItem(7999).href, last));
  EXPECT_EQ(last.end, fs::file_size(path) - 1);
}

struct TxtSection : TxtBookTest {
  static Section::BuildParams params() {
    Section::BuildParams p;
    p.fontId = 1;
    p.viewportWidth = 460;
    p.viewportHeight = 760;
    p.embeddedStyle = true;
    p.inlineFootnotePreviews = true;
    return p;
  }
  static std::string bytes(const std::string& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  }
  static std::string longText() {
    std::string text = "第一章 雨\n";
    for (int i = 0; i < 1500; ++i) text += "　　雨下了" + std::to_string(i) + "天，路上沒有人。\n";
    return text;
  }
  // Builds a slice a millisecond, for as long as `goOn` says; how many it took.
  template <typename GoOn>
  static int slices(Section& section, GoOn&& goOn) {
    const host_clock::Ticking tick(1);
    int steps = 0;
    while (goOn()) {
      ++steps;
      const auto step = section.stepSectionBuild(params(), 1);
      EXPECT_NE(step, Section::BuildStep::Failed);
      if (step == Section::BuildStep::Done || step == Section::BuildStep::Failed || steps > 200000) break;
    }
    return steps;
  }
  std::shared_ptr<Epub> loaded(const char* cache) const {
    fs::create_directories(work / cache);
    auto epub = std::make_shared<Epub>(path, (work / cache).string());
    EXPECT_TRUE(epub->load(true, false));
    return epub;
  }
  GfxRenderer renderer;
};

TEST_F(TxtSection, SlicesMakeTheSameFilesAsOneCall) {
  write(longText());
  const auto whole = loaded("whole");
  const auto sliced = loaded("sliced");
  Section one(whole, 0, renderer);
  ASSERT_TRUE(one.createSectionFile(params(), {}, true));
  Section many(sliced, 0, renderer);
  EXPECT_GT(slices(many, [] { return true; }), 10);
  ASSERT_TRUE(one.loadSectionFile(params()));
  ASSERT_TRUE(many.loadSectionFile(params()));
  EXPECT_GT(one.pageCount, 5);
  EXPECT_EQ(one.pageCount, many.pageCount);
  int files = 0;
  for (const auto& entry : fs::recursive_directory_iterator(whole->getCachePath() + "/spines")) {
    if (!entry.is_regular_file()) continue;
    const auto twin = fs::path(sliced->getCachePath()) / fs::relative(entry.path(), whole->getCachePath());
    EXPECT_EQ(bytes(entry.path().string()), bytes(twin.string())) << twin;
    files++;
  }
  EXPECT_GE(files, 2) << "the HTML and the pages";
}

TEST_F(TxtSection, AWholeHtmlIsKeptAndACutOneIsMadeAgain) {
  write(longText());
  const auto epub = loaded("cache");
  const std::string html = Section::sectionHtmlCachePath(epub->getCachePath(), 0);
  {
    Section section(epub, 0, renderer);
    ASSERT_TRUE(section.createSectionFile(params(), {}, true));
  }
  const std::string text = bytes(html);
  ASSERT_NE(text.find("雨下了1499天"), std::string::npos);

  // Kept: a mark put into it is still there after another build.
  std::string marked = text;
  marked.replace(marked.find("雨下了7天"), 3, "雪");
  std::ofstream(html, std::ios::binary) << marked;
  {
    Section section(epub, 0, renderer);
    ASSERT_TRUE(section.createSectionFile(params(), {}, true));
  }
  EXPECT_EQ(bytes(html), marked);

  // Cut short, as by a power loss: written again.
  std::ofstream(html, std::ios::binary) << marked.substr(0, marked.size() / 2);
  {
    Section section(epub, 0, renderer);
    ASSERT_TRUE(section.createSectionFile(params(), {}, true));
  }
  EXPECT_EQ(bytes(html), text);
}

TEST_F(TxtSection, ABuildStoppedHalfwayStartsAgain) {
  write(longText());
  const auto epub = loaded("cache");
  const std::string html = Section::sectionHtmlCachePath(epub->getCachePath(), 0);
  {
    Section section(epub, 0, renderer);
    slices(section, [&] { return !fs::exists(html) || fs::file_size(html) < 5000; });
    ASSERT_TRUE(section.hasActiveBuild());
    section.abortSectionBuild();
  }
  Section section(epub, 0, renderer);
  ASSERT_TRUE(section.createSectionFile(params(), {}, true));
  EXPECT_NE(bytes(html).find("雨下了1499天"), std::string::npos);
}

TEST_F(TxtSection, AnEmptyFileHasAPage) {
  write("");
  Section section(loaded("cache"), 0, renderer);
  ASSERT_TRUE(section.createSectionFile(params(), {}, true));
}

TEST_F(TxtBookTest, ASearchFindsItsText) {
  struct Hits final : BookSearch::HitSink {
    void add(const BookSearch::Hit&) override {}
  };
  write("第一章 雨\n雨。\n第二章 雪\n山上的雪\n");
  Epub epub = book();
  ASSERT_TRUE(epub.load(true, false));
  const BookSearch::Pattern pattern("山上的雪");
  for (const int spine : {0, 1}) {
    Hits hits;
    size_t count = 0;
    BookSearch::ChapterSearch chapter(pattern, false, hits, 4, count, 0, 100);
    ASSERT_TRUE(chapter.begin());
    ASSERT_TRUE(epub.readItemContentsToStream(epub.getSpineItem(spine).href, chapter.sink(), 1024, chapter.stopFlag()));
    ASSERT_TRUE(chapter.finish());
    EXPECT_EQ(count, static_cast<size_t>(spine)) << spine;
  }
}

TEST_F(TxtBookTest, WhatOnlyAnArchiveHasIsNotLookedFor) {
  write("第一章 雨\n雨。\n");
  Epub epub = book();
  ASSERT_TRUE(epub.load(true, false));
  uint32_t offset = 0;
  uint32_t size = 0;
  uint8_t bytes[16];
  size_t length = 0;
  const std::string href = epub.getSpineItem(0).href;
  EXPECT_FALSE(epub.getStoredItemRange(href, &offset, &size));
  EXPECT_EQ(epub.readItemHeaderBytes(href, bytes, sizeof(bytes)), 0U);
  EXPECT_EQ(epub.readItemContentsToBytes(href, &length), nullptr);
}

TEST_F(TxtBookTest, ItsNameAloneIsKnownWithoutAScan) {
  write("第一章 雨\n雨。\n");
  Epub epub = book();
  ASSERT_TRUE(epub.loadForMetadata());
  EXPECT_EQ(epub.getTitle(), "Rain");
  EXPECT_FALSE(epub.loadForCover());
  EXPECT_TRUE(epub.coverKnownAbsent());
  EXPECT_FALSE(fs::exists(epub.getCachePath() + "/book.bin"));
}

}  // namespace
