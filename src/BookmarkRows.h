#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "GlobalBookmarkIndex.h"

// The home screen's bookmark list as rows: each book with bookmarks gives a heading, then one row per bookmark.
//
// Worked out from the index on each call, which walks the books and not the bookmarks. A table of rows was one heap
// block that grew with the bookmarks, through a push_back that reboots the device when no such block is free.
namespace BookmarkRows {

using Entries = std::vector<GlobalBookmarkIndex::Entry>;

struct Row {
  size_t bookIndex = 0;      // into the index's entries
  bool isHeading = false;    // the book's title
  size_t bookmarkIndex = 0;  // into that entry's bookmarks (0 for a heading)
};

inline int count(const Entries& entries) {
  size_t rows = 0;
  for (const auto& entry : entries) {
    if (!entry.bookmarks.empty()) rows += 1 + entry.bookmarks.size();
  }
  return static_cast<int>(rows);
}

// Nothing for an index outside the list.
inline std::optional<Row> at(const Entries& entries, const int index) {
  if (index < 0) return std::nullopt;
  size_t left = static_cast<size_t>(index);
  for (size_t book = 0; book < entries.size(); ++book) {
    const size_t bookmarks = entries[book].bookmarks.size();
    if (bookmarks == 0) continue;
    if (left == 0) return Row{book, true, 0};
    if (left <= bookmarks) return Row{book, false, left - 1};
    left -= 1 + bookmarks;
  }
  return std::nullopt;
}

// The row of one bookmark of the book at `sourcePath`; nothing when it is not listed.
inline std::optional<int> find(const Entries& entries, const std::string& sourcePath, const size_t bookmarkIndex) {
  size_t heading = 0;
  for (const auto& entry : entries) {
    if (entry.bookmarks.empty()) continue;
    if (entry.sourcePath == sourcePath) {
      if (bookmarkIndex >= entry.bookmarks.size()) return std::nullopt;
      return static_cast<int>(heading + 1 + bookmarkIndex);
    }
    heading += 1 + entry.bookmarks.size();
  }
  return std::nullopt;
}

}  // namespace BookmarkRows
