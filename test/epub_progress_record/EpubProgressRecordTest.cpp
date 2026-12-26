#include <gtest/gtest.h>

#include <string>

#include "activities/reader/EpubProgressRecord.h"

namespace {

EpubProgressRecord sample() {
  EpubProgressRecord r;
  r.spineIndex = 1733;  // above 255: both bytes of every field matter
  r.page = 300;
  r.pageCount = 412;
  r.percent = 87;
  return r;
}

TEST(EpubProgressRecord, WithoutAParagraphItIsTheSevenByteRecordEveryReaderKnows) {
  uint8_t data[EpubProgressRecord::kMaxSize];
  ASSERT_EQ(7u, sample().encode(data, BookFormat::Epub));
  // The prefix the sleep screen and the home progress badge read: spine, page, pageCount, percent.
  EXPECT_EQ(1733, data[0] | (data[1] << 8));
  EXPECT_EQ(300, data[2] | (data[3] << 8));
  EXPECT_EQ(412, data[4] | (data[5] << 8));
  EXPECT_EQ(87, data[6]);
}

TEST(EpubProgressRecord, AParagraphRoundTrips) {
  EpubProgressRecord r = sample();
  r.paragraph = 1025;
  uint8_t data[EpubProgressRecord::kMaxSize];
  const size_t size = r.encode(data, BookFormat::Epub);
  ASSERT_EQ(9u, size);

  const auto back = EpubProgressRecord::decode(data, size, BookFormat::Epub);
  ASSERT_TRUE(back.has_value());
  EXPECT_EQ(1733, back->spineIndex);
  EXPECT_EQ(300, back->page);
  EXPECT_EQ(412, back->pageCount);
  EXPECT_EQ(87, back->percent);
  ASSERT_TRUE(back->paragraph.has_value());
  EXPECT_EQ(1025, *back->paragraph);
}

TEST(EpubProgressRecord, ParagraphZeroIsNotAnAnchor) {
  EpubProgressRecord r = sample();
  r.paragraph = 0;  // the LUT's "no <p> opened yet"
  uint8_t data[EpubProgressRecord::kMaxSize];
  EXPECT_EQ(7u, r.encode(data, BookFormat::Epub));

  const uint8_t zeroTail[9] = {1, 0, 2, 0, 3, 0, 50, 0, 0};
  const auto decoded = EpubProgressRecord::decode(zeroTail, sizeof(zeroTail), BookFormat::Epub);
  ASSERT_TRUE(decoded.has_value());
  EXPECT_FALSE(decoded->paragraph.has_value());
}

// Files written by earlier firmware must keep loading exactly as before.
TEST(EpubProgressRecord, ReadsEveryOlderSize) {
  const uint8_t data[9] = {5, 0, 12, 0, 40, 0, 33, 7, 0};

  const auto four = EpubProgressRecord::decode(data, 4, BookFormat::Epub);
  ASSERT_TRUE(four.has_value());
  EXPECT_EQ(5, four->spineIndex);
  EXPECT_EQ(12, four->page);
  EXPECT_EQ(0, four->pageCount) << "unknown, so nothing is rescaled against it";

  const auto six = EpubProgressRecord::decode(data, 6, BookFormat::Epub);
  ASSERT_TRUE(six.has_value());
  EXPECT_EQ(40, six->pageCount);

  const auto seven = EpubProgressRecord::decode(data, 7, BookFormat::Epub);
  ASSERT_TRUE(seven.has_value());
  EXPECT_EQ(33, seven->percent);
  EXPECT_FALSE(seven->paragraph.has_value());

  const auto eight = EpubProgressRecord::decode(data, 8, BookFormat::Epub);
  ASSERT_TRUE(eight.has_value()) << "a torn paragraph write still restores the page";
  EXPECT_FALSE(eight->paragraph.has_value());
}

// A card that comes from CrossPoint: bytes 6-9 are its text offset, here 0x00020164. Read as ours they were a book at
// 100 % whose place is paragraph 513.
TEST(EpubProgressRecord, OfACrossPointRecordOnlyThePageIsTaken) {
  const uint8_t data[10] = {5, 0, 12, 0, 40, 0, 0x64, 0x01, 0x02, 0x00};
  const auto record = EpubProgressRecord::decode(data, sizeof(data), BookFormat::Epub);
  ASSERT_TRUE(record.has_value());
  EXPECT_EQ(5, record->spineIndex);
  EXPECT_EQ(12, record->page);
  EXPECT_EQ(40, record->pageCount);
  EXPECT_EQ(0, record->percent);
  EXPECT_FALSE(record->paragraph.has_value());
  EXPECT_FALSE(record->shown.has_value());
  EXPECT_FALSE(record->visibleOffset.has_value());
}

EpubProgressRecord::Shown sampleShown() {
  EpubProgressRecord::Shown shown;
  shown.chapterPage = 314;  // above 255, like the fields above
  shown.chapterTotal = 1027;
  shown.printedPage = "(42)";
  return shown;
}

TEST(EpubProgressRecord, WhatTheReaderShowedRoundTrips) {
  EpubProgressRecord r = sample();
  r.paragraph = 1025;
  r.shown = sampleShown();
  uint8_t data[EpubProgressRecord::kMaxSize];
  const size_t size = r.encode(data, BookFormat::Epub);

  const auto back = EpubProgressRecord::decode(data, size, BookFormat::Epub);
  ASSERT_TRUE(back.has_value());
  EXPECT_EQ(1733, back->spineIndex);
  EXPECT_EQ(300, back->page);
  ASSERT_TRUE(back->paragraph.has_value());
  EXPECT_EQ(1025, *back->paragraph);
  ASSERT_TRUE(back->shown.has_value());
  EXPECT_EQ(314, back->shown->chapterPage);
  EXPECT_EQ(1027, back->shown->chapterTotal);
  EXPECT_EQ("(42)", back->shown->printedPage);
}

TEST(EpubProgressRecord, WhatTheReaderShowedLeavesThePrefixAlone) {
  EpubProgressRecord r = sample();
  r.shown = sampleShown();
  uint8_t data[EpubProgressRecord::kMaxSize];
  r.encode(data, BookFormat::Epub);
  // The home progress badge and older firmware read only this far.
  EXPECT_EQ(1733, data[0] | (data[1] << 8));
  EXPECT_EQ(300, data[2] | (data[3] << 8));
  EXPECT_EQ(412, data[4] | (data[5] << 8));
  EXPECT_EQ(87, data[6]);
}

TEST(EpubProgressRecord, WhatTheReaderShowedNeedsNoParagraph) {
  EpubProgressRecord r = sample();
  r.shown = sampleShown();
  uint8_t data[EpubProgressRecord::kMaxSize];
  const auto back = EpubProgressRecord::decode(data, r.encode(data, BookFormat::Epub), BookFormat::Epub);
  ASSERT_TRUE(back.has_value());
  EXPECT_FALSE(back->paragraph.has_value()) << "the paragraph slot is written as 0, the LUT's none";
  ASSERT_TRUE(back->shown.has_value());
  EXPECT_EQ(314, back->shown->chapterPage);
}

TEST(EpubProgressRecord, AChapterWithNoPrintedPageRoundTrips) {
  EpubProgressRecord r = sample();
  r.shown = EpubProgressRecord::Shown{};
  r.shown->chapterPage = 3;
  r.shown->chapterTotal = 5;
  uint8_t data[EpubProgressRecord::kMaxSize];
  const auto back = EpubProgressRecord::decode(data, r.encode(data, BookFormat::Epub), BookFormat::Epub);
  ASSERT_TRUE(back.has_value() && back->shown.has_value());
  EXPECT_EQ(5, back->shown->chapterTotal);
  EXPECT_TRUE(back->shown->printedPage.empty());
}

TEST(EpubProgressRecord, APrintedPageTooLongToStoreIsLeftOutNotCut) {
  EpubProgressRecord r = sample();
  r.shown = sampleShown();
  r.shown->printedPage = std::string("(") + std::string(EpubProgressRecord::kMaxPrintedPage, 'x') + ")";
  uint8_t data[EpubProgressRecord::kMaxSize];
  const auto back = EpubProgressRecord::decode(data, r.encode(data, BookFormat::Epub), BookFormat::Epub);
  ASSERT_TRUE(back.has_value() && back->shown.has_value());
  EXPECT_TRUE(back->shown->printedPage.empty());
  EXPECT_EQ(1027, back->shown->chapterTotal) << "the chapter position survives without the label";
}

TEST(EpubProgressRecord, ATornTailKeepsThePosition) {
  EpubProgressRecord r = sample();
  r.paragraph = 1025;
  r.shown = sampleShown();
  uint8_t data[EpubProgressRecord::kMaxSize];
  const size_t size = r.encode(data, BookFormat::Epub);

  // Cut inside the label, and inside the fixed part after the paragraph.
  for (const size_t cut : {size - 1, size_t{12}}) {
    const auto back = EpubProgressRecord::decode(data, cut, BookFormat::Epub);
    ASSERT_TRUE(back.has_value()) << cut;
    EXPECT_EQ(300, back->page) << cut;
    ASSERT_TRUE(back->paragraph.has_value()) << cut;
    EXPECT_EQ(1025, *back->paragraph) << cut;
    EXPECT_FALSE(back->shown.has_value()) << cut;
  }
}

TEST(EpubProgressRecord, AVisibleOffsetRoundTrips) {
  EpubProgressRecord r = sample();
  r.paragraph = 1025;
  r.shown = EpubProgressRecord::Shown{12, 40, "(42)"};
  r.visibleOffset = 0x01020304;
  uint8_t data[EpubProgressRecord::kMaxSize];
  const size_t size = r.encode(data, BookFormat::Epub);
  ASSERT_EQ(14u + 4u + 4u, size);

  const auto back = EpubProgressRecord::decode(data, size, BookFormat::Epub);
  ASSERT_TRUE(back.has_value());
  ASSERT_TRUE(back->visibleOffset.has_value());
  EXPECT_EQ(0x01020304u, *back->visibleOffset);
  EXPECT_EQ("(42)", back->shown->printedPage);
  EXPECT_EQ(1025, *back->paragraph);
}

// The start of a chapter is an offset like any other, not "none".
TEST(EpubProgressRecord, AVisibleOffsetOfZeroIsKept) {
  EpubProgressRecord r = sample();
  r.visibleOffset = 0;
  uint8_t data[EpubProgressRecord::kMaxSize];
  const auto back = EpubProgressRecord::decode(data, r.encode(data, BookFormat::Epub), BookFormat::Epub);
  ASSERT_TRUE(back.has_value());
  ASSERT_TRUE(back->visibleOffset.has_value());
  EXPECT_EQ(0u, *back->visibleOffset);
}

TEST(EpubProgressRecord, AVisibleOffsetFitsBehindTheLongestLabel) {
  EpubProgressRecord r = sample();
  r.shown = EpubProgressRecord::Shown{1, 2, std::string(EpubProgressRecord::kMaxPrintedPage, 'x')};
  r.visibleOffset = 77;
  r.picture = {3, 9};
  uint8_t data[EpubProgressRecord::kMaxSize];
  const size_t size = r.encode(data, BookFormat::Epub);
  ASSERT_EQ(EpubProgressRecord::kMaxSize, size);
  EXPECT_EQ(77u, *EpubProgressRecord::decode(data, size, BookFormat::Epub)->visibleOffset);
}

// A page with nothing but a picture: which of those before the text, or that it is none of them. One torn inside it
// does not say, nor does one from before it was written.
TEST(EpubProgressRecord, ThePictureOfAnOffsetRoundTrips) {
  EpubProgressRecord r = sample();
  r.shown = EpubProgressRecord::Shown{12, 40, "(42)"};
  r.visibleOffset = 77;
  using PicturePage = EpubProgressRecord::PicturePage;
  uint8_t data[EpubProgressRecord::kMaxSize];
  const size_t withoutOne = r.encode(data, BookFormat::Epub);
  EXPECT_EQ(PicturePage::kUnknown, EpubProgressRecord::decode(data, withoutOne, BookFormat::Epub)->picture.number);

  r.picture = {PicturePage::kNone, 0};
  ASSERT_EQ(withoutOne + 4, r.encode(data, BookFormat::Epub));
  EXPECT_EQ(PicturePage::kNone, EpubProgressRecord::decode(data, withoutOne + 4, BookFormat::Epub)->picture.number);

  r.picture = {0, 2};
  const size_t size = r.encode(data, BookFormat::Epub);
  ASSERT_EQ(withoutOne + 4, size);
  for (size_t cut = withoutOne; cut <= size; ++cut) {
    const auto back = EpubProgressRecord::decode(data, cut, BookFormat::Epub);
    ASSERT_TRUE(back.has_value()) << cut;
    EXPECT_EQ(77u, back->visibleOffset.value_or(0)) << cut;
    EXPECT_EQ(cut == size ? 0 : PicturePage::kUnknown, back->picture.number) << cut;
    EXPECT_EQ(cut == size ? 2 : 0, back->picture.of) << cut;
  }
}

// A record from before the offset, or one torn inside it, keeps everything else.
TEST(EpubProgressRecord, ATornOffsetIsDroppedAlone) {
  EpubProgressRecord r = sample();
  r.shown = EpubProgressRecord::Shown{12, 40, "(42)"};
  r.visibleOffset = 77;
  uint8_t data[EpubProgressRecord::kMaxSize];
  const size_t size = r.encode(data, BookFormat::Epub);
  for (size_t cut = size - 4; cut < size; ++cut) {
    const auto back = EpubProgressRecord::decode(data, cut, BookFormat::Epub);
    ASSERT_TRUE(back.has_value()) << cut;
    EXPECT_FALSE(back->visibleOffset.has_value()) << cut;
    EXPECT_TRUE(back->shown.has_value()) << cut;
  }
}

// The old TXT reader's record is of 7 bytes, and holds something else.
TEST(EpubProgressRecord, ATxtsIsNeverAsShortAsTheOldReaders) {
  uint8_t data[EpubProgressRecord::kMaxSize];
  const size_t size = sample().encode(data, BookFormat::Txt);
  EXPECT_EQ(EpubProgressRecord::kMinTxtSize, size);
  const auto back = EpubProgressRecord::decode(data, size, BookFormat::Txt);
  ASSERT_TRUE(back.has_value());
  EXPECT_EQ(sample().page, back->page);
  EXPECT_FALSE(back->paragraph.has_value());
  EXPECT_FALSE(EpubProgressRecord::decode(data, 7, BookFormat::Txt).has_value());
  EXPECT_EQ(EpubProgressRecord::kMinTxtSize, sample().encode(data, BookFormat::Markdown));
  EXPECT_FALSE(EpubProgressRecord::decode(data, 7, BookFormat::Markdown).has_value());
  EXPECT_TRUE(EpubProgressRecord::decode(data, 7, BookFormat::Epub).has_value());
}

TEST(EpubProgressRecord, RejectsWhatWasAlwaysRejected) {
  const uint8_t data[9] = {};
  EXPECT_FALSE(EpubProgressRecord::decode(data, 0, BookFormat::Epub).has_value());
  EXPECT_FALSE(EpubProgressRecord::decode(data, 3, BookFormat::Epub).has_value());
  EXPECT_FALSE(EpubProgressRecord::decode(data, 5, BookFormat::Epub).has_value())
      << "a torn write of the 6-byte record";
}

}  // namespace
