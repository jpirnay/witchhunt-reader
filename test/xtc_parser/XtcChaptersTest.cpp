// The chapter list of an XTC book is read from the file as it is asked for, however long it is.

#include <gtest/gtest.h>

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "XtcParser.h"
#include "XtcTestBook.h"
#include "test/shims/HostTempDir.h"

namespace {

using xtc::ChapterInfo;
using xtc::XtcError;
using xtc::XtcParser;
using xtc_test::putLE;

constexpr uint16_t PAGES = 6000;

// An entry of the chapter table, its pages counted from 1 as in the file.
struct Entry {
  std::string name;
  uint16_t start;
  uint16_t end;
};

// Chapters of ten pages each.
std::vector<Entry> tenPageChapters(const int count) {
  std::vector<Entry> entries;
  for (int i = 0; i < count; i++) {
    entries.push_back(
        {"Chapter " + std::to_string(i + 1), static_cast<uint16_t>(i * 10 + 1), static_cast<uint16_t>(i * 10 + 10)});
  }
  return entries;
}

class XtcChapters : public testing::Test {
 protected:
  void TearDown() override {
    parser.close();
    HalFile::failReadsFrom = -1;
    std::filesystem::remove(path);
  }

  // A book of PAGES pages: header and metadata, `entries`, `after`, the page table, and one page they all share.
  void open(const std::vector<Entry>& entries, const std::vector<uint8_t>& after = {}) {
    constexpr uint64_t TABLE = 256;
    const uint64_t pageTable = TABLE + entries.size() * 96 + after.size();
    const uint64_t page = pageTable + PAGES * 16;
    std::vector<uint8_t> out;
    putLE(out, xtc::XTC_MAGIC, 4);
    putLE(out, 0x0001, 2);  // version 1.0
    putLE(out, PAGES, 2);
    putLE(out, 0, 3);  // readDirection, hasMetadata, hasThumbnails
    putLE(out, 1, 1);  // hasChapters
    putLE(out, 0, 4);  // currentPage
    putLE(out, 0, 8);  // metadataOffset
    putLE(out, pageTable, 8);
    putLE(out, page, 8);  // dataOffset
    putLE(out, 0, 8);     // thumbOffset
    putLE(out, TABLE, 4);
    out.resize(TABLE);
    for (const Entry& e : entries) {
      std::string name = e.name;
      name.resize(80, '\0');
      out.insert(out.end(), name.begin(), name.end());
      putLE(out, e.start, 2);
      putLE(out, e.end, 2);
      putLE(out, 0, 12);
    }
    out.insert(out.end(), after.begin(), after.end());
    for (int i = 0; i < PAGES; i++) {
      putLE(out, page, 8);
      putLE(out, 22 + 16, 4);
      putLE(out, 16, 2);
      putLE(out, 8, 2);
    }
    putLE(out, xtc::XTG_MAGIC, 4);
    out.resize(out.size() + 18 + 16);

    const std::string name =
        std::string("xtc_chapters_") + testing::UnitTest::GetInstance()->current_test_info()->name() + ".xtc";
    path = (hostTempDir() / name).string();
    FILE* f = std::fopen(path.c_str(), "wb");
    ASSERT_NE(f, nullptr);
    std::fwrite(out.data(), 1, out.size(), f);
    std::fclose(f);
    ASSERT_EQ(parser.open(path.c_str()), XtcError::OK);
  }

  // "name start-end" of the chapters `first` to `first + count - 1`, pages counted from 0.
  std::vector<std::string> window(const size_t first, const size_t count) {
    std::vector<std::string> seen;
    parser.visitChapters(first, [&](const size_t index, const ChapterInfo& chapter) {
      EXPECT_EQ(index, first + seen.size());
      seen.push_back(std::string(chapter.name) + " " + std::to_string(chapter.startPage) + "-" +
                     std::to_string(chapter.endPage));
      return seen.size() < count;
    });
    return seen;
  }

  XtcParser parser;
  std::string path;
};

using Rows = std::vector<std::string>;

TEST_F(XtcChapters, AWindowOfTheList) {
  open(tenPageChapters(20));
  EXPECT_EQ(parser.chapterCount(), 20u);
  EXPECT_EQ(window(0, 2), (Rows{"Chapter 1 0-9", "Chapter 2 10-19"}));
  EXPECT_EQ(window(18, 5), (Rows{"Chapter 19 180-189", "Chapter 20 190-199"}));
  EXPECT_EQ(window(20, 5), Rows{});
}

// The list ended at the 200th, without a word: the rest of the book could not be reached by chapter.
TEST_F(XtcChapters, ABookOfFiveHundredChaptersHasThemAll) {
  open(tenPageChapters(500));
  EXPECT_EQ(parser.chapterCount(), 500u);
  EXPECT_EQ(window(498, 9), (Rows{"Chapter 499 4980-4989", "Chapter 500 4990-4999"}));
}

TEST_F(XtcChapters, AnEmptyEntryEndsTheList) {
  auto entries = tenPageChapters(3);
  entries.push_back({"", 0, 0});
  entries.push_back({"Behind the end", 100, 110});
  open(entries);
  EXPECT_EQ(parser.chapterCount(), 3u);
  EXPECT_EQ(window(2, 9), Rows{"Chapter 3 20-29"});
}

TEST_F(XtcChapters, EntriesThatNameNoPageAreLeftOut) {
  auto entries = tenPageChapters(5);
  entries[1] = {"Past the end", PAGES + 1, PAGES + 2};
  entries[2] = {"Backwards", 50, 40};
  entries[4].end = PAGES + 100;
  open(entries);
  const Rows fromTheSecond = {"Chapter 4 30-39", "Chapter 5 40-5999"};
  EXPECT_EQ(window(1, 2), fromTheSecond);
  EXPECT_EQ(window(2, 1), Rows{fromTheSecond[1]});
  EXPECT_EQ(parser.chapterCount(), 3u);
  // Once counted, a list with gaps must not be read by position.
  EXPECT_EQ(window(1, 2), fromTheSecond);
  EXPECT_EQ(window(2, 1), Rows{fromTheSecond[1]});
}

// A name may fill its 80 bytes and then has no NUL.
TEST_F(XtcChapters, ANameOfEightyBytesIsWhole) {
  const std::string name(80, 'n');
  open({{name, 1, 5}});
  EXPECT_EQ(window(0, 1), Rows{name + " 0-4"});
}

// No end mark, and other data before the page table: a white picture is no list of chapters.
TEST_F(XtcChapters, OtherDataBehindTheListIsNotReadToItsEnd) {
  open(tenPageChapters(300), std::vector<uint8_t>(1024 * 1024, 0xFF));
  EXPECT_EQ(parser.chapterCount(), 300u);
  const size_t before = HalFile::bytesRead;
  parser.visitChapters(0, [](size_t, const ChapterInfo&) { return true; });
  EXPECT_LE(HalFile::bytesRead - before, 340u * 96);
}

// It was taken for a book without chapters until it was opened again.
TEST_F(XtcChapters, ACardErrorIsNotAnEmptyList) {
  open(tenPageChapters(20));
  HalFile::failReadsFrom = 300;
  EXPECT_EQ(parser.chapterCount(), 0u);
  EXPECT_FALSE(parser.visitChapters(0, [](size_t, const ChapterInfo&) { return true; }));
  HalFile::failReadsFrom = -1;
  EXPECT_EQ(parser.chapterCount(), 20u);
}

TEST_F(XtcChapters, TheChapterStartsAroundAPage) {
  open(tenPageChapters(500));
  EXPECT_EQ(parser.chapterStartAfter(0), std::optional<uint16_t>(10));
  EXPECT_EQ(parser.chapterStartAfter(4985), std::optional<uint16_t>(4990));
  EXPECT_EQ(parser.chapterStartAfter(4990), std::nullopt);
  EXPECT_EQ(parser.chapterStartBefore(4995), std::optional<uint16_t>(4990));
  EXPECT_EQ(parser.chapterStartBefore(4990), std::optional<uint16_t>(4980));
  EXPECT_EQ(parser.chapterStartBefore(0), std::nullopt);
}

// The last start read before the error is far from the page asked about.
TEST_F(XtcChapters, NoChapterStartBeforeAPageWhereTheCardFailsOnTheWay) {
  open(tenPageChapters(500));
  HalFile::failReadsFrom = 5000;
  EXPECT_EQ(parser.chapterStartBefore(4995), std::nullopt);
  EXPECT_EQ(parser.chapterStartAfter(0), std::optional<uint16_t>(10));  // found before the error
  HalFile::failReadsFrom = -1;
  EXPECT_EQ(parser.chapterStartBefore(4995), std::optional<uint16_t>(4990));
}

TEST_F(XtcChapters, TheFileIsClosedAfterwards) {
  HalFile::trackOpenPaths = true;
  open(tenPageChapters(20));
  parser.chapterCount();
  window(3, 4);
  EXPECT_FALSE(HalFile::isOpenPath(path));
  HalFile::trackOpenPaths = false;
}

}  // namespace
