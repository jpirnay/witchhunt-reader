#pragma once

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "../Activity.h"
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
// The display list is a flat vector of rows, where each row is either a book
// header separator or a bookmark entry belonging to the preceding header.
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
  struct Row {
    bool isSeparator = false;
    size_t bookIndex = 0;      // index into GlobalBookmarkIndex entries
    size_t bookmarkIndex = 0;  // index within that entry's bookmarks (separator: ignored)
    std::string chapter;       // what an unnamed bookmark shows, read from the book's cache when first drawn
  };

  ButtonNavigator buttonNavigator;
  std::vector<Row> rows;
  std::optional<GlobalBookmarkIndex::Hold> indexHold;  // from onEnter to onExit: rows index into getEntries()
  int selectorIndex = 0;
  ReturnHint restoreHint;

  // The cache the labels of one book are read from, open while a frame is drawn. Null for a book that has none.
  std::unique_ptr<BookMetadataCache> labelBook;
  std::optional<size_t> labelBookIndex;

  void rebuildRows();
  // The bookmark a row stands for; null for a separator.
  const BookmarkStore::Bookmark* bookmarkOf(int index) const;
  // These two read the card for a row not drawn before, and so run under the render lock.
  std::string getRowTitle(int index);
  const std::string& chapterOf(Row& row, const BookmarkStore::Bookmark& bookmark);
  // The page of a bookmark that shows its chapter: beside the title, where a long one cannot push it off the row.
  std::string getRowValue(int index) const;
  bool isSeparatorRow(int index) const;
  int firstSelectableIndex() const;

  void openSelected();
  void deleteSelected();
  void renameSelected();

  // Changes the index in RAM, the rows and the selection as one step under the render lock, because render() keeps
  // references into them while it reads the card. Saves the index after it.
  template <typename Change>
  void changeIndex(Change&& change);

  // Apply a mutation to the underlying per-book BookmarkStore + global index.
  // `op` is invoked with the loaded store; it should mutate and return true
  // when something changed worth persisting.
  template <typename Op>
  void mutateBook(size_t bookIndex, Op&& op);
};
