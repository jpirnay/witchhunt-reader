#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "Bookmark.h"

// One bookmark of a book deleted or renamed in the book's file, for a screen that is not the book's reader: a new file
// is written from the old one, bookmark by bookmark. BookmarkStore, which the reader has, holds all of them.
namespace bookmark_file {

// A bookmark as a list shows it.
struct Listed {
  size_t index = 0;  // its place among the book's bookmarks
  size_t count = 0;  // how many the book has
  const Bookmark& bookmark;
};

enum class EditResult : uint8_t {
  Done,
  Changed,  // the book has other bookmarks than the list says, and so nothing was done: the place may be another's
  Failed,   // not read or not written: the file is as it was
};

EditResult deleteBookmark(const std::string& cacheDir, const Listed& listed);
EditResult renameBookmark(const std::string& cacheDir, const Listed& listed, const std::string& name);

}  // namespace bookmark_file
