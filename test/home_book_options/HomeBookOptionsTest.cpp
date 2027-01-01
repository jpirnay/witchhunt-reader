#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "activities/home/FileMenuRows.h"
#include "activities/home/HomeTakeUp.h"
#include "activities/home/HomeTouchTarget.h"
#include "components/themes/lyra/CarouselCoverLayout.h"

namespace {

using Kind = HomeTouchTarget::Kind;

// ---- Which book a touch falls on -----------------------------------------------------------------

class HomeTouch : public ::testing::Test {
 protected:
  void TearDown() override {
    TapTargets::homeCovers().invalidate();
    TapTargets::homeMenu().invalidate();
  }

  static void expect(const Kind kind, const int index, const HomeTouchTarget& target) {
    EXPECT_EQ(static_cast<int>(kind), static_cast<int>(target.kind));
    EXPECT_EQ(index, target.index);
  }
};

// Classic, Lyra and the Lyra Tiles card: the newest book above the menu.
TEST_F(HomeTouch, OneBookAboveTheMenu) {
  TapTargets::Recorder::Builder covers;
  covers.add(20, 60, 440, 240, 0);
  TapTargets::homeCovers().record(covers);
  TapTargets::Recorder::Builder menu;
  for (int i = 0; i < 4; ++i) menu.add(20, 320 + i * 60, 440, 50, i);
  TapTargets::homeMenu().record(menu);

  expect(Kind::Book, 0, HomeTouchTarget::at(240, 150, 1, 4));
  expect(Kind::Menu, 2, HomeTouchTarget::at(240, 450, 1, 4));
  expect(Kind::None, -1, HomeTouchTarget::at(240, 310, 1, 4));
  expect(Kind::None, -1, HomeTouchTarget::at(5, 150, 1, 4));
}

// The Also reading row of Lyra Tiles: the card is book 0, the books beside one another under it follow.
TEST_F(HomeTouch, TheBooksUnderTheCard) {
  TapTargets::Recorder::Builder covers;
  covers.add(20, 60, 500, 240, 0);
  for (int i = 0; i < 3; ++i) covers.add(20 + i * 170, 340, 160, 120, i + 1);
  TapTargets::homeCovers().record(covers);

  expect(Kind::Book, 0, HomeTouchTarget::at(270, 200, 4, 0));
  expect(Kind::Book, 1, HomeTouchTarget::at(60, 400, 4, 0));
  expect(Kind::Book, 3, HomeTouchTarget::at(400, 400, 4, 0));
  expect(Kind::None, -1, HomeTouchTarget::at(185, 400, 4, 0));
}

// The carousel: a side cover is its own book, and where it slides behind the centre one the centre's is meant.
TEST_F(HomeTouch, TheCarouselsNeighbours) {
  constexpr CarouselCoverLayout::Dimensions dims{300, 450, 200, 300, 60, 10};
  const CarouselCoverLayout::Slots slots = CarouselCoverLayout::compute(dims, 540, 60, /*centerIdx=*/0, 5);
  TapTargets::Recorder::Builder covers;
  for (const CarouselCoverLayout::Slot* slot : {&slots.centre, &slots.left, &slots.right}) {
    const CarouselCoverLayout::Slot seen = CarouselCoverLayout::clampToScreen(*slot, 540, 960);
    covers.add(seen.x, seen.y, seen.w, seen.h, seen.bookIndex);
  }
  TapTargets::homeCovers().record(covers);

  expect(Kind::Book, 0, HomeTouchTarget::at(270, 300, 5, 0));
  expect(Kind::Book, 4, HomeTouchTarget::at(30, 300, 5, 0));
  expect(Kind::Book, 1, HomeTouchTarget::at(520, 300, 5, 0));
  expect(Kind::Book, 0, HomeTouchTarget::at(slots.centre.x + 5, 300, 5, 0));
}

// The targets are the last frame's: one for a book or an entry Home no longer has falls on nothing.
TEST_F(HomeTouch, ATargetOfAnOlderFrame) {
  TapTargets::Recorder::Builder covers;
  covers.add(0, 0, 100, 100, 2);
  TapTargets::homeCovers().record(covers);
  TapTargets::Recorder::Builder menu;
  menu.add(0, 200, 100, 100, 5);
  TapTargets::homeMenu().record(menu);

  expect(Kind::Book, 2, HomeTouchTarget::at(50, 50, 3, 6));
  expect(Kind::None, -1, HomeTouchTarget::at(50, 50, 2, 6));
  expect(Kind::Menu, 5, HomeTouchTarget::at(50, 250, 3, 6));
  expect(Kind::None, -1, HomeTouchTarget::at(50, 250, 3, 5));
}

// ---- What the Options offer ----------------------------------------------------------------------

std::vector<StrId> rowsFor(const char* path, const FileMenuRows::ListSource source) {
  FileMenuRows::Offers offers;
  offers.source = source;
  offers.fetchAndOpen = true;
  offers.goToFolder = true;
  offers.fileManagement = false;
  const FileMenuRows::Rows rows = FileMenuRows::forFile(path, offers);
  return std::vector<StrId>(rows.begin(), rows.end());
}

// A book on Home has the actions it has on the Recent tab, Remove from recents and not from the card among them.
TEST(HomeBookOptions, AreTheRecentTabsActions) {
  using FileMenuRows::ListSource;
  EXPECT_EQ(rowsFor("/Books/Emma.epub", ListSource::Home),
            (std::vector<StrId>{StrId::STR_OPEN, StrId::STR_FETCH_AND_OPEN, StrId::STR_MARK_AS_READ, StrId::STR_INFO,
                                StrId::STR_DELETE_CACHE, StrId::STR_REMOVE_FROM_RECENTS, StrId::STR_GO_TO_FOLDER}));
  for (const char* path : {"/a.epub", "/a.xtc", "/a.xtch", "/a.txt", "/a.md"}) {
    EXPECT_EQ(rowsFor(path, ListSource::Home), rowsFor(path, ListSource::Recents)) << path;
  }
}

// ---- Where Home takes up afterwards --------------------------------------------------------------

std::vector<RecentBook> books(const std::vector<std::string>& paths) {
  std::vector<RecentBook> list;
  for (const std::string& path : paths) {
    RecentBook book;
    book.path = path;
    list.push_back(book);
  }
  return list;
}

std::vector<std::string> pathsOf(const std::vector<RecentBook>& list) {
  std::vector<std::string> paths;
  for (const RecentBook& book : list) paths.push_back(book.path);
  return paths;
}

using Paths = std::vector<std::string>;

TEST(HomeTakeUp, AChangedBookStaysSelectedInItsPlace) {
  const HomeTakeUp next = HomeTakeUp::after(books({"/a", "/b", "/c"}), "/b", "/b");
  EXPECT_EQ(next.front, "/a");
  EXPECT_EQ(next.select, "/b");
}

TEST(HomeTakeUp, AMovedBookIsFollowed) {
  const HomeTakeUp next = HomeTakeUp::after(books({"/a", "/b"}), "/a", "/COMPLETED/a");
  EXPECT_EQ(next.front, "/COMPLETED/a");
  EXPECT_EQ(next.select, "/COMPLETED/a");
}

TEST(HomeTakeUp, TheBookAfterTakesARemovedOnesPlace) {
  EXPECT_EQ(HomeTakeUp::after(books({"/a", "/b", "/c"}), "/a", "").front, "/b");
  EXPECT_EQ(HomeTakeUp::after(books({"/a", "/b", "/c"}), "/a", "").select, "/b");
  EXPECT_EQ(HomeTakeUp::after(books({"/a", "/b", "/c"}), "/b", "").front, "/a");
  EXPECT_EQ(HomeTakeUp::after(books({"/a", "/b", "/c"}), "/b", "").select, "/c");
  // The last one has none after it: the one before.
  EXPECT_EQ(HomeTakeUp::after(books({"/a", "/b", "/c"}), "/c", "").select, "/b");
}

TEST(HomeTakeUp, NothingIsLeftOfAListOfOne) {
  const HomeTakeUp next = HomeTakeUp::after(books({"/a"}), "/a", "");
  EXPECT_EQ(next.front, "");
  EXPECT_EQ(next.select, "");
}

// Swiped two books on, c is on the card. Its cache deleted, it stays there; taken off the list, d follows, and the
// book that moves up into the list goes where the newest-first order has it.
TEST(HomeTakeUp, TheBookASwipeBroughtStaysInFront) {
  const std::vector<RecentBook> shown = books({"/c", "/d", "/e", "/a", "/b"});

  std::vector<RecentBook> list = books({"/a", "/b", "/c", "/d", "/e"});
  HomeTakeUp::bringToFront(list, HomeTakeUp::after(shown, "/c", "/c").front);
  EXPECT_EQ(pathsOf(list), (Paths{"/c", "/d", "/e", "/a", "/b"}));

  list = books({"/a", "/b", "/d", "/e", "/f"});
  HomeTakeUp::bringToFront(list, HomeTakeUp::after(shown, "/c", "").front);
  EXPECT_EQ(pathsOf(list), (Paths{"/d", "/e", "/f", "/a", "/b"}));
}

TEST(HomeTakeUp, AnUnknownFrontLeavesTheNewestFirst) {
  std::vector<RecentBook> list = books({"/a", "/b"});
  HomeTakeUp::bringToFront(list, "/gone");
  EXPECT_EQ(pathsOf(list), (Paths{"/a", "/b"}));
  HomeTakeUp::bringToFront(list, "");
  EXPECT_EQ(pathsOf(list), (Paths{"/a", "/b"}));
}

}  // namespace
