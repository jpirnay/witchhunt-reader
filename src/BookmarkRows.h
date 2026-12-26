#pragma once

#include <cstddef>
#include <optional>
#include <string>

#include "GlobalBookmarkIndex.h"

// The home screen's bookmark list as rows: each book with bookmarks gives a heading, then one row per bookmark.
//
// Worked out from the index on each call, which walks the books and not the bookmarks. A table of rows was one heap
// block that grew with the bookmarks, through a push_back that reboots the device when no such block is free.
namespace BookmarkRows {

using View = GlobalBookmarkIndex::View;

struct Row {
  size_t bookIndex = 0;      // into the index's books
  bool isHeading = false;    // the book's title
  size_t bookmarkIndex = 0;  // into that book's bookmarks (0 for a heading)
};

inline int count(const View& index) {
  size_t rows = 0;
  for (size_t book = 0; book < index.bookCount(); ++book) {
    const size_t bookmarks = index.bookmarkCount(book);
    if (bookmarks != 0) rows += 1 + bookmarks;
  }
  return static_cast<int>(rows);
}

// Nothing for a number outside the list.
inline std::optional<Row> at(const View& index, const int row) {
  if (row < 0) return std::nullopt;
  size_t left = static_cast<size_t>(row);
  for (size_t book = 0; book < index.bookCount(); ++book) {
    const size_t bookmarks = index.bookmarkCount(book);
    if (bookmarks == 0) continue;
    if (left == 0) return Row{book, true, 0};
    if (left <= bookmarks) return Row{book, false, left - 1};
    left -= 1 + bookmarks;
  }
  return std::nullopt;
}

// The row of one bookmark of the book at `sourcePath`; nothing when it is not listed.
inline std::optional<int> find(const View& index, const std::string& sourcePath, const size_t bookmarkIndex) {
  const auto found = index.find(sourcePath);
  if (!found || bookmarkIndex >= index.bookmarkCount(*found)) return std::nullopt;
  size_t heading = 0;
  for (size_t book = 0; book < *found; ++book) {
    const size_t bookmarks = index.bookmarkCount(book);
    if (bookmarks != 0) heading += 1 + bookmarks;
  }
  return static_cast<int>(heading + 1 + bookmarkIndex);
}

}  // namespace BookmarkRows
