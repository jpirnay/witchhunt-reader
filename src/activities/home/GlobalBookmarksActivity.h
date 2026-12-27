#pragma once

#include <I18n.h>

#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "../Activity.h"
#include "BookmarkEdit.h"
#include "GlobalBookmarkIndex.h"
#include "util/ButtonNavigator.h"

class BookMetadataCache;
struct Rect;

// Home-screen activity that aggregates bookmarks from every indexed book and
// jumps directly into the chosen book/position on Confirm.
//
// Data source: GlobalBookmarkIndex (persisted at /.crosspoint/global_bookmarks.bin).
// Reconciles against the filesystem on entry (drops entries whose source file
// has disappeared).
//
// The rows (GlobalBookmarkIndex::View) are a heading for each book and one for each of its bookmarks. What they show is
// read from the index on the card as they are drawn: neither the books' texts nor their bookmarks are held here.
class GlobalBookmarksActivity final : public Activity {
 public:
  bool drawsBookText() const override { return true; }
  explicit GlobalBookmarksActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, ReturnHint restoreHint = {})
      : Activity("GlobalBookmarks", renderer, mappedInput), restoreHint(std::move(restoreHint)) {}
  ~GlobalBookmarksActivity() override;

  void onEnter() override;
  void onExit() override;
  // Tap on a list row -> move the selection there; ActivityManager then synthesizes Confirm.
  ListRowTap::Result selectListRow(int index) override;
  // A swipe must not reach Left/Right, which are Rename and Delete here. Consumed without effect.
  bool pageList(ListPageDirection direction) override;
  void loop() override;
  void render(RenderLock&&) override;

 private:
  // What a row shows, kept from the frame that read it from the card.
  struct DrawnRow {
    int row = -1;
    std::string title;
    // The page of a bookmark that shows its chapter: beside the title, where a long one cannot push it off the row.
    std::string value;
  };
  // A bookmark and its book, read from the index for an action on it.
  struct Selected {
    size_t bookmarkIndex = 0;
    size_t bookmarkCount = 0;  // of the book
    GlobalBookmarkIndex::Book book;
    Bookmark bookmark;
  };

  ButtonNavigator buttonNavigator;
  // By row modulo the size. A page with more rows than that only reads some of them again on each frame. Fixed at
  // 1.7 KB on the C3, however many bookmarks there are.
  std::array<DrawnRow, 32> drawnRows;
  // The rows, from onEnter() to onExit(). Changes on the loop task and under the render lock only, as the file does.
  GlobalBookmarkIndex::View index;
  // render() and what it calls, under the render lock; and the loop task's own, which need not wait for a frame.
  GlobalBookmarkIndex::View::Reader drawingRows{index};
  GlobalBookmarkIndex::View::Reader inputRows{index};
  int selectorIndex = 0;
  ReturnHint restoreHint;

  // The book the rows are read for, while a frame is drawn, and the cache its chapters are named from. Null for a book
  // that has none, or whose bookmarks did not ask for a chapter yet.
  std::optional<uint32_t> rowBookAt;  // GlobalBookmarkIndex::View::Row::book
  GlobalBookmarkIndex::Book rowBook;
  std::unique_ptr<BookMetadataCache> rowBookCache;
  bool rowBookCacheTried = false;

  int rowCount() const;
  bool isSeparatorRow(int index);  // on the loop task
  // These read the card for a row not drawn before, and so run under the render lock; closeCard() after the last row.
  const DrawnRow& drawnRow(int row);
  std::string chapterOf(const Bookmark& bookmark);
  void closeCard();

  // The bookmark the selection is on. Nothing on a heading, or when the card does not give it.
  std::optional<Selected> readSelected();
  void openSelected();
  void deleteSelected();
  void renameSelected();

  // Puts the index `prepared` (GlobalBookmarkIndex::prepareFromCard()) in place, and the rows and the selection with
  // it: one step under the render lock, because render() reads the index from the card. Says so when the card failed.
  void changeIndex(GlobalBookmarkIndex::Prepared prepared);

  // After a bookmark was changed in its book's file (BookmarkEdit.h): brings the index up to date, also where the book
  // had other bookmarks than listed and nothing was done, which the reader is told. `failed` is what they are told when
  // the card did not take the change.
  void finishEdit(const Selected& selected, bookmark_file::EditResult result, StrId failed);
};
