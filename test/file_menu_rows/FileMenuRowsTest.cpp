#include <gtest/gtest.h>

#include <string_view>
#include <vector>

#include "activities/home/FileMenuRows.h"

namespace {

using FileMenuRows::ListSource;
using FileMenuRows::Offers;
using Ids = std::vector<StrId>;

Ids rowsFor(const std::string_view path, const Offers& offers) {
  const FileMenuRows::Rows rows = FileMenuRows::forFile(path, offers);
  return Ids(rows.begin(), rows.end());
}

// What Browse Files passes, and what the Library's other tabs do.
constexpr Offers kFolder{};
constexpr Offers kRecents{.source = ListSource::Recents, .goToFolder = true, .fileManagement = false};
constexpr Offers kIndex{.source = ListSource::Index, .goToFolder = true, .fileManagement = false};

TEST(FileMenuRows, ABookInAFolder) {
  EXPECT_EQ(rowsFor("/Books/Emma.epub", kFolder),
            (Ids{StrId::STR_OPEN, StrId::STR_MARK_AS_READ, StrId::STR_INFO, StrId::STR_DELETE_CACHE, StrId::STR_REMOVE,
                 StrId::STR_MOVE_TO_FOLDER, StrId::STR_NEW_FOLDER, StrId::STR_SEARCH, StrId::STR_SEARCH_ALL}));
}

// The longest menu there is fits: a result of a search, with KOReader sync set up.
TEST(FileMenuRows, ASearchResultAlsoGoesToItsFolder) {
  Offers offers;
  offers.fetchAndOpen = true;
  offers.goToFolder = true;
  EXPECT_EQ(rowsFor("/Books/Emma.epub", offers),
            (Ids{StrId::STR_OPEN, StrId::STR_FETCH_AND_OPEN, StrId::STR_MARK_AS_READ, StrId::STR_INFO,
                 StrId::STR_DELETE_CACHE, StrId::STR_REMOVE, StrId::STR_MOVE_TO_FOLDER, StrId::STR_NEW_FOLDER,
                 StrId::STR_GO_TO_FOLDER, StrId::STR_SEARCH, StrId::STR_SEARCH_ALL}));
}

TEST(FileMenuRows, OnRecentsRemoveTakesTheBookOffTheList) {
  EXPECT_EQ(rowsFor("/Books/Emma.epub", kRecents),
            (Ids{StrId::STR_OPEN, StrId::STR_MARK_AS_READ, StrId::STR_INFO, StrId::STR_DELETE_CACHE,
                 StrId::STR_REMOVE_FROM_RECENTS, StrId::STR_GO_TO_FOLDER}));
}

TEST(FileMenuRows, OnNewAndAuthorsRemoveDeletesTheBook) {
  EXPECT_EQ(rowsFor("/Books/Emma.epub", kIndex),
            (Ids{StrId::STR_OPEN, StrId::STR_MARK_AS_READ, StrId::STR_INFO, StrId::STR_DELETE_CACHE, StrId::STR_REMOVE,
                 StrId::STR_GO_TO_FOLDER, StrId::STR_REFRESH_LIBRARY}));
}

// Only an EPUB has a position on the KOReader server, and a text has no Info and no Delete Book Cache.
TEST(FileMenuRows, TheBooksOwnKindDecides) {
  Offers offers = kRecents;
  offers.fetchAndOpen = true;
  EXPECT_EQ(rowsFor("/a.epub", offers),
            (Ids{StrId::STR_OPEN, StrId::STR_FETCH_AND_OPEN, StrId::STR_MARK_AS_READ, StrId::STR_INFO,
                 StrId::STR_DELETE_CACHE, StrId::STR_REMOVE_FROM_RECENTS, StrId::STR_GO_TO_FOLDER}));
  EXPECT_EQ(rowsFor("/a.xtc", offers),
            (Ids{StrId::STR_OPEN, StrId::STR_MARK_AS_READ, StrId::STR_INFO, StrId::STR_DELETE_CACHE,
                 StrId::STR_REMOVE_FROM_RECENTS, StrId::STR_GO_TO_FOLDER}));
  const Ids text{StrId::STR_OPEN, StrId::STR_MARK_AS_READ, StrId::STR_REMOVE_FROM_RECENTS, StrId::STR_GO_TO_FOLDER};
  EXPECT_EQ(rowsFor("/a.txt", offers), text);
  EXPECT_EQ(rowsFor("/a.md", offers), text);
}

TEST(FileMenuRows, APictureCanBecomeTheSleepScreen) {
  const Ids picture{StrId::STR_OPEN,       StrId::STR_SET_SLEEP_SCREEN, StrId::STR_REMOVE,    StrId::STR_MOVE_TO_FOLDER,
                    StrId::STR_NEW_FOLDER, StrId::STR_SEARCH,           StrId::STR_SEARCH_ALL};
  EXPECT_EQ(rowsFor("/a.bmp", kFolder), picture);
  EXPECT_EQ(rowsFor("/a.jpg", kFolder), picture);
  EXPECT_EQ(rowsFor("/a.png", kFolder), picture);
}

TEST(FileMenuRows, AFileTheReaderCannotOpen) {
  EXPECT_EQ(rowsFor("/a.zip", kFolder), (Ids{StrId::STR_REMOVE, StrId::STR_MOVE_TO_FOLDER, StrId::STR_NEW_FOLDER,
                                             StrId::STR_SEARCH, StrId::STR_SEARCH_ALL}));
}

TEST(FileMenuRows, TheFirmwarePickerOnlyRemovesAnImage) {
  Offers picker;
  picker.fileManagement = false;
  EXPECT_EQ(rowsFor("/firmware.bin", picker), (Ids{StrId::STR_REMOVE, StrId::STR_SEARCH, StrId::STR_SEARCH_ALL}));
  EXPECT_EQ(rowsFor("/a.zip", picker), (Ids{StrId::STR_SEARCH, StrId::STR_SEARCH_ALL}));
}

}  // namespace
