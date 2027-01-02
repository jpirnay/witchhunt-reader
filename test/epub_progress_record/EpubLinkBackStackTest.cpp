#include <gtest/gtest.h>

#include <cstring>

#include "activities/reader/EpubLinkBackStack.h"

namespace {

using Entry = EpubLinkBackStack::Entry;
constexpr int kMax = EpubLinkBackStack::kMaxDepth;
constexpr int kSpines = 2000;

Entry entry(const int spine, const int page, const int pageCount = 0, const uint16_t paragraph = 0) {
  Entry e;
  e.spineIndex = spine;
  e.pageNumber = page;
  e.pageCount = pageCount;
  e.paragraphIndex = paragraph;
  e.hasParagraph = paragraph != 0;
  return e;
}

// As the reader pushes one for a link it follows.
Entry link(const int spine, const int page) {
  Entry e = entry(spine, page);
  e.openDetour = true;
  return e;
}

TEST(EpubLinkBackStack, AFullStackRoundTrips) {
  // Above 255 in every field: both bytes of each matter. The middle entry has no paragraph and no
  // page count, as one recorded mid-build on a chapter of wrapped paragraphs is stored.
  Entry stack[kMax] = {entry(1733, 300, 412, 1025), entry(5, 12), entry(1999, 65535, 700, 4096)};
  uint8_t data[EpubLinkBackStack::kMaxSize];
  const size_t size = EpubLinkBackStack::encode(stack, kMax, data);
  ASSERT_EQ(EpubLinkBackStack::kMaxSize, size);

  Entry back[kMax];
  ASSERT_EQ(kMax, EpubLinkBackStack::decode(data, size, kSpines, back));
  for (int i = 0; i < kMax; i++) {
    EXPECT_EQ(stack[i].spineIndex, back[i].spineIndex) << i;
    EXPECT_EQ(stack[i].pageNumber, back[i].pageNumber) << i;
    EXPECT_EQ(stack[i].pageCount, back[i].pageCount) << i;
    EXPECT_EQ(stack[i].hasParagraph, back[i].hasParagraph) << i;
    EXPECT_EQ(stack[i].paragraphIndex, back[i].paragraphIndex) << i;
  }
}

// A page of pictures starts at the offset of the text after them, so an entry says which of them it is, that it is on
// the text, or that nobody knows.
TEST(EpubLinkBackStack, AnEntryKeepsItsPlaceInTheText) {
  using Picture = EpubProgressRecord::PicturePage;
  Entry stack[kMax] = {entry(1, 2, 30), entry(1, 4, 30), entry(1, 9, 30)};
  stack[0].visibleOffset = 0x12345678;
  stack[0].picture = {300, 412};
  stack[1].visibleOffset = 70000;
  stack[1].picture = {Picture::kNone, 0};
  uint8_t data[EpubLinkBackStack::kMaxSize];
  const size_t size = EpubLinkBackStack::encode(stack, kMax, data);

  Entry back[kMax];
  ASSERT_EQ(kMax, EpubLinkBackStack::decode(data, size, kSpines, back));
  EXPECT_EQ(0x12345678u, back[0].visibleOffset);
  EXPECT_EQ(300, back[0].picture.number);
  EXPECT_EQ(412, back[0].picture.of);
  EXPECT_EQ(70000u, back[1].visibleOffset);
  EXPECT_EQ(Picture::kNone, back[1].picture.number);
  EXPECT_EQ(std::nullopt, back[2].visibleOffset);
  EXPECT_EQ(Picture::kUnknown, back[2].picture.number);
}

// linkstack.bin as 2.58 and 2.60.0-rc.1 write it: an update keeps the way back.
TEST(EpubLinkBackStack, AStackFromBeforeTheTextWasKeptIsRead) {
  const uint8_t old[] = {1, 2, 0xC5, 0x06, 0x2C, 0x01, 0x9C, 0x01, 0x01, 0x04, 5, 0, 12, 0, 0, 0, 0, 0};
  Entry back[kMax];
  ASSERT_EQ(2, EpubLinkBackStack::decode(old, sizeof(old), kSpines, back));
  EXPECT_EQ(1733, back[0].spineIndex);
  EXPECT_EQ(300, back[0].pageNumber);
  EXPECT_EQ(412, back[0].pageCount);
  EXPECT_EQ(1025, back[0].paragraphIndex);
  EXPECT_EQ(5, back[1].spineIndex);
  EXPECT_EQ(12, back[1].pageNumber);
  for (int i = 0; i < 2; i++) {
    EXPECT_EQ(std::nullopt, back[i].visibleOffset) << i;
    EXPECT_EQ(EpubProgressRecord::PicturePage::kUnknown, back[i].picture.number) << i;
  }
  EXPECT_EQ(0, EpubLinkBackStack::decode(old, sizeof(old) - 1, kSpines, back));
}

// The same from 2.60, with the place in the text and no jumps: none of its entries lapses.
TEST(EpubLinkBackStack, AStackFromBeforeJumpsWereKeptIsRead) {
  const uint8_t old[] = {2, 1, 7, 0, 3, 0, 20, 0, 9, 0, 0x78, 0x56, 0x34, 0x12, 2, 0, 5, 0};
  Entry back[kMax];
  ASSERT_EQ(1, EpubLinkBackStack::decode(old, sizeof(old), kSpines, back));
  EXPECT_EQ(7, back[0].spineIndex);
  EXPECT_EQ(3, back[0].pageNumber);
  EXPECT_EQ(0x12345678u, back[0].visibleOffset);
  EXPECT_EQ(2, back[0].picture.number);
  EXPECT_EQ(5, back[0].picture.of);
  EXPECT_EQ(0, back[0].pagesLeft);
  EXPECT_EQ(0, EpubLinkBackStack::decode(old, sizeof(old) - 1, kSpines, back));
}

TEST(EpubLinkBackStack, AShallowStackStoresOnlyItsEntries) {
  Entry stack[kMax] = {entry(7, 3, 20, 9)};
  uint8_t data[EpubLinkBackStack::kMaxSize];
  const size_t size = EpubLinkBackStack::encode(stack, 1, data);
  EXPECT_EQ(2 + EpubLinkBackStack::kEntrySize, size);

  Entry back[kMax];
  ASSERT_EQ(1, EpubLinkBackStack::decode(data, size, kSpines, back));
  EXPECT_EQ(7, back[0].spineIndex);
  EXPECT_EQ(9, back[0].paragraphIndex);
}

TEST(EpubLinkBackStack, AnEmptyStackIsNoFile) {
  Entry stack[kMax] = {};
  uint8_t data[EpubLinkBackStack::kMaxSize];
  EXPECT_EQ(0u, EpubLinkBackStack::encode(stack, 0, data));
}

TEST(EpubLinkBackStack, AParagraphNotMarkedValidIsNotStored) {
  Entry stack[kMax] = {entry(1, 2)};
  stack[0].paragraphIndex = 77;  // stale value behind hasParagraph == false
  uint8_t data[EpubLinkBackStack::kMaxSize];
  const size_t size = EpubLinkBackStack::encode(stack, 1, data);

  Entry back[kMax];
  ASSERT_EQ(1, EpubLinkBackStack::decode(data, size, kSpines, back));
  EXPECT_FALSE(back[0].hasParagraph);
  EXPECT_EQ(0, back[0].paragraphIndex) << "0 is the paragraph LUT's none";
}

TEST(EpubLinkBackStack, AFullStackDropsItsOldestEntry) {
  Entry stack[kMax] = {};
  int depth = 0;
  for (int jump = 1; jump <= kMax + 1; jump++) EpubLinkBackStack::push(stack, depth, link(jump, jump * 10));

  ASSERT_EQ(kMax, depth);
  // Back from the newest jump returns to where it was made; the first origin is the one given up.
  EXPECT_EQ(kMax + 1, stack[depth - 1].spineIndex);
  for (int i = 0; i < kMax; i++) EXPECT_EQ(i + 2, stack[i].spineIndex) << i;
}

TEST(EpubLinkBackStack, PushBelowCapacityAppends) {
  Entry stack[kMax] = {};
  int depth = 0;
  EpubLinkBackStack::push(stack, depth, link(4, 1));
  EpubLinkBackStack::push(stack, depth, link(9, 2));
  ASSERT_EQ(2, depth);
  EXPECT_TRUE(EpubLinkBackStack::onDetour(stack, depth));
  EXPECT_EQ(4, stack[0].spineIndex);
  EXPECT_EQ(9, stack[1].spineIndex);
}

// A stack loaded from linkstack.bin is for Back only: the KOSync push on sleep is skipped while a
// link followed THIS session is still open.
TEST(EpubLinkBackStack, ALoadedStackIsNotALinkFollowedThisSession) {
  Entry stack[kMax] = {entry(1, 1), entry(2, 2)};
  int depth = 2;  // as decode() leaves it

  EpubLinkBackStack::push(stack, depth, link(3, 3));
  EXPECT_EQ(3, depth);
  EXPECT_TRUE(EpubLinkBackStack::onDetour(stack, depth));

  EpubLinkBackStack::pop(depth);  // back from the link followed this session
  EXPECT_EQ(2, depth);
  EXPECT_FALSE(EpubLinkBackStack::onDetour(stack, depth)) << "the sleep push is due again";

  EpubLinkBackStack::pop(depth);  // back from a loaded entry
  EXPECT_EQ(1, depth);
  EXPECT_FALSE(EpubLinkBackStack::onDetour(stack, depth));
}

// The mark is the reader's, not the book's: a stack saved with a link open is loaded without it.
TEST(EpubLinkBackStack, AnOpenDetourIsNotStored) {
  const Entry stack[kMax] = {link(1, 1)};
  ASSERT_TRUE(EpubLinkBackStack::onDetour(stack, 1));
  uint8_t data[EpubLinkBackStack::kMaxSize];
  const size_t size = EpubLinkBackStack::encode(stack, 1, data);

  Entry back[kMax];
  ASSERT_EQ(1, EpubLinkBackStack::decode(data, size, kSpines, back));
  EXPECT_FALSE(EpubLinkBackStack::onDetour(back, 1));
}

TEST(EpubLinkBackStack, AnEmptyStackIsNoDetour) {
  const Entry stack[kMax] = {link(1, 1)};  // as left behind by a pop
  EXPECT_FALSE(EpubLinkBackStack::onDetour(stack, 0));
}

// The reader on chapter 3 page 10 follows a note into the notes chapter (spine 7), then the note's
// "Return" link back to its marker. The return lands on the page it was followed from, so the
// stack unwinds to empty, as two presses of Back would have: Back no longer goes to the note, and
// the session has no link open any more.
TEST(EpubLinkBackStack, AReturnLinkUnwindsToBelowItsOrigin) {
  Entry stack[kMax] = {};
  int depth = 0;
  EpubLinkBackStack::push(stack, depth, link(3, 10));  // the note marker, tapped
  EpubLinkBackStack::push(stack, depth, link(7, 2));   // the note's Return, tapped

  const int target = EpubLinkBackStack::returnDepth(stack, depth, 3, 10);
  ASSERT_EQ(0, target);
  while (depth > target) EpubLinkBackStack::pop(depth);
  EXPECT_EQ(0, depth);
  EXPECT_FALSE(EpubLinkBackStack::onDetour(stack, depth)) << "the sleep push is due again";
}

// The marker's id names the page of a nearby line, so the return can land a page either side.
TEST(EpubLinkBackStack, AReturnMayLandAPageEitherSideOfItsOrigin) {
  const Entry stack[kMax] = {entry(3, 10), entry(7, 2)};
  EXPECT_EQ(0, EpubLinkBackStack::returnDepth(stack, 2, 3, 9));
  EXPECT_EQ(0, EpubLinkBackStack::returnDepth(stack, 2, 3, 11));
  EXPECT_EQ(-1, EpubLinkBackStack::returnDepth(stack, 2, 3, 8));
  EXPECT_EQ(-1, EpubLinkBackStack::returnDepth(stack, 2, 3, 12));
  EXPECT_EQ(-1, EpubLinkBackStack::returnDepth(stack, 2, 4, 10)) << "another spine is a new detour";
}

// The newest entry was pushed for the link being checked, so landing near it is no return: a link
// to the next page ("see the figure below") is a detour like any other.
TEST(EpubLinkBackStack, TheEntryPushedForTheLinkItselfIsNeverMatched) {
  const Entry stack[kMax] = {entry(3, 10), entry(3, 40)};
  EXPECT_EQ(-1, EpubLinkBackStack::returnDepth(stack, 1, 3, 11));
  EXPECT_EQ(-1, EpubLinkBackStack::returnDepth(stack, 2, 3, 40));
  EXPECT_EQ(-1, EpubLinkBackStack::returnDepth(stack, 0, 3, 10));
}

// Two detours deep, the return from the inner note unwinds only that one: the newest match wins,
// and Back then returns to where the first link was followed from.
TEST(EpubLinkBackStack, TheNewestMatchingOriginIsTheOneReturnedTo) {
  const Entry stack[kMax] = {entry(3, 10), entry(3, 11), entry(7, 2)};
  EXPECT_EQ(1, EpubLinkBackStack::returnDepth(stack, 3, 3, 11));
  EXPECT_EQ(1, EpubLinkBackStack::returnDepth(stack, 3, 3, 10)) << "within a page of both";
  EXPECT_EQ(0, EpubLinkBackStack::returnDepth(stack, 3, 3, 9));
}

// Reading on page 10 of chapter 3, the reader goes to chapter 8 from the contents, then to 9, then to 12: Back goes to
// where they were reading, in one step.
TEST(EpubLinkBackStack, JumpsInARowShareTheFirstOrigin) {
  Entry stack[kMax] = {};
  int depth = 0;
  const Entry reading = entry(3, 10), passed = entry(8, 0);
  EXPECT_TRUE(EpubLinkBackStack::pushJump(stack, depth, reading));
  EXPECT_FALSE(EpubLinkBackStack::pushJump(stack, depth, passed)) << "nothing new for the file";
  EXPECT_FALSE(EpubLinkBackStack::pushJump(stack, depth, std::nullopt)) << "the chapter was not laid out yet";
  ASSERT_EQ(1, depth);
  EXPECT_EQ(3, stack[0].spineIndex);
  EXPECT_EQ(10, stack[0].pageNumber);
  EXPECT_TRUE(EpubLinkBackStack::jumpOpen(stack, depth));
}

// Once the reader has settled at the new place, Back leaves the book again.
TEST(EpubLinkBackStack, AJumpLapsesOnceTheReaderHasReadOn) {
  Entry stack[kMax] = {};
  int depth = 0;
  const Entry reading = entry(3, 10);
  EpubLinkBackStack::pushJump(stack, depth, reading);
  for (int page = 1; page < EpubLinkBackStack::kPagesReadOn; page++) {
    EXPECT_TRUE(EpubLinkBackStack::readOn(stack, depth));
    ASSERT_EQ(1, depth) << page;
  }
  EXPECT_TRUE(EpubLinkBackStack::readOn(stack, depth));
  EXPECT_EQ(0, depth);
  EXPECT_FALSE(EpubLinkBackStack::readOn(stack, depth)) << "nothing left to lapse";
}

// A further jump after a page or two is still the search for the place: the whole stretch is theirs again.
TEST(EpubLinkBackStack, AFurtherJumpStartsTheCountAnew) {
  Entry stack[kMax] = {};
  int depth = 0;
  const Entry reading = entry(3, 10), looked = entry(8, 2);
  EpubLinkBackStack::pushJump(stack, depth, reading);
  EpubLinkBackStack::readOn(stack, depth);
  EpubLinkBackStack::readOn(stack, depth);
  EXPECT_TRUE(EpubLinkBackStack::pushJump(stack, depth, looked)) << "the count is part of the file";
  ASSERT_EQ(1, depth);
  EXPECT_EQ(3, stack[0].spineIndex);
  EXPECT_EQ(EpubLinkBackStack::kPagesReadOn, stack[0].pagesLeft);
}

// The next jump after that is from where they read, not from the place before.
TEST(EpubLinkBackStack, AJumpAfterReadingOnHasItsOwnOrigin) {
  Entry stack[kMax] = {};
  int depth = 0;
  const Entry first = entry(3, 10), second = entry(8, 6);
  EpubLinkBackStack::pushJump(stack, depth, first);
  for (int page = 0; page < EpubLinkBackStack::kPagesReadOn; page++) EpubLinkBackStack::readOn(stack, depth);
  EpubLinkBackStack::pushJump(stack, depth, second);
  ASSERT_EQ(1, depth);
  EXPECT_EQ(8, stack[0].spineIndex);
}

TEST(EpubLinkBackStack, AJumpFromAnUnknownPlaceLeavesNoEntry) {
  Entry stack[kMax] = {};
  int depth = 0;
  EXPECT_FALSE(EpubLinkBackStack::pushJump(stack, depth, std::nullopt));
  EXPECT_EQ(0, depth);
}

// A link is a detour however long its target is read, and the jump below it lapses on its own.
TEST(EpubLinkBackStack, ALinkStaysWhileTheJumpBelowItLapses) {
  Entry stack[kMax] = {};
  int depth = 0;
  const Entry reading = entry(3, 10);
  EpubLinkBackStack::pushJump(stack, depth, reading);
  EpubLinkBackStack::push(stack, depth, link(8, 1));
  for (int page = 0; page < 3 * EpubLinkBackStack::kPagesReadOn; page++) EpubLinkBackStack::readOn(stack, depth);
  ASSERT_EQ(1, depth);
  EXPECT_EQ(8, stack[0].spineIndex);
  EXPECT_TRUE(EpubLinkBackStack::onDetour(stack, depth));
  EXPECT_FALSE(EpubLinkBackStack::readOn(stack, depth)) << "a link alone does not count: no file to write anew";
}

// From a link's target the reader jumps elsewhere: Back goes to that target, then to the link.
TEST(EpubLinkBackStack, AJumpFromALinksTargetGoesOnTop) {
  Entry stack[kMax] = {};
  int depth = 0;
  EpubLinkBackStack::push(stack, depth, link(3, 10));
  const Entry note = entry(7, 2);
  EpubLinkBackStack::pushJump(stack, depth, note);
  ASSERT_EQ(2, depth);
  EXPECT_EQ(7, stack[1].spineIndex);
  EXPECT_EQ(3, stack[0].spineIndex);
}

// The sleep push to the sync server is due after a jump: the new place is where the reader is.
TEST(EpubLinkBackStack, AJumpIsNoDetour) {
  Entry stack[kMax] = {};
  int depth = 0;
  const Entry reading = link(3, 10);
  EpubLinkBackStack::pushJump(stack, depth, reading);
  EXPECT_FALSE(EpubLinkBackStack::onDetour(stack, depth));
}

// Over sleep and a reopen a jump goes on lapsing where it was.
TEST(EpubLinkBackStack, AJumpsCountIsStored) {
  Entry stack[kMax] = {};
  int depth = 0;
  const Entry reading = entry(3, 10);
  EpubLinkBackStack::push(stack, depth, link(1, 1));
  EpubLinkBackStack::pushJump(stack, depth, reading);
  EpubLinkBackStack::readOn(stack, depth);
  uint8_t data[EpubLinkBackStack::kMaxSize];
  const size_t size = EpubLinkBackStack::encode(stack, depth, data);

  Entry back[kMax];
  ASSERT_EQ(2, EpubLinkBackStack::decode(data, size, kSpines, back));
  EXPECT_EQ(0, back[0].pagesLeft);
  EXPECT_EQ(EpubLinkBackStack::kPagesReadOn - 1, back[1].pagesLeft);
}

TEST(EpubLinkBackStack, PopOnAnEmptyStackDoesNothing) {
  int depth = 0;
  EpubLinkBackStack::pop(depth);
  EXPECT_EQ(0, depth);
}

class EpubLinkBackStackRejects : public ::testing::Test {
 protected:
  void SetUp() override {
    Entry stack[kMax] = {entry(1, 2, 3, 4), entry(5, 6, 7, 8)};
    uint8_t encoded[EpubLinkBackStack::kMaxSize];
    size = EpubLinkBackStack::encode(stack, 2, encoded);
    std::memcpy(data, encoded, size);
    for (Entry& e : out) e = entry(42, 42);
  }

  // A rejected file must leave the reader's stack exactly as it was.
  void expectRejected(const uint8_t* bytes, const size_t n, const int spineCount = kSpines) {
    EXPECT_EQ(0, EpubLinkBackStack::decode(bytes, n, spineCount, out));
    for (const Entry& e : out) EXPECT_EQ(42, e.spineIndex);
  }

  uint8_t data[EpubLinkBackStack::kMaxSize + 1] = {};  // one spare byte, for the over-long file
  size_t size = 0;
  Entry out[kMax];
};

TEST_F(EpubLinkBackStackRejects, ATornFile) {
  expectRejected(data, 0);
  expectRejected(data, 1);
  expectRejected(data, size - 1);
}

TEST_F(EpubLinkBackStackRejects, AFileLongerThanItsDepth) { expectRejected(data, size + 1); }

TEST_F(EpubLinkBackStackRejects, AnotherVersion) {
  data[0] = EpubLinkBackStack::kVersion + 1;
  expectRejected(data, size);
}

TEST_F(EpubLinkBackStackRejects, ADepthOutOfRange) {
  data[1] = 0;
  expectRejected(data, 2);
  data[1] = kMax + 1;
  expectRejected(data, 2 + (kMax + 1) * EpubLinkBackStack::kEntrySize);
}

TEST_F(EpubLinkBackStackRejects, AnEntryForASpineTheBookNoLongerHas) {
  // The second entry names spine 5: a book of five spines (0..4) cannot take the stack, and the
  // first entry, valid on its own, is not kept without it.
  expectRejected(data, size, 5);
  EXPECT_EQ(2, EpubLinkBackStack::decode(data, size, 6, out));
}

// The upstream format (crosspoint-reader links.bin: depth, then spine and page per entry) must
// not read as a stack if it ever lands under this name.
TEST_F(EpubLinkBackStackRejects, UpstreamsLayout) {
  const uint8_t upstream[] = {1, 3, 0, 12, 0};
  expectRejected(upstream, sizeof(upstream));
}

}  // namespace
