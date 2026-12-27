#include "BookmarkEdit.h"

#include <Logging.h>

#include "BookmarkStore.h"

namespace bookmark_file {
namespace {

// With a name the listed bookmark gets it, without one it goes.
EditResult rewrite(const std::string& cacheDir, const Listed& listed, const std::string* const name) {
  BookmarkStore store;
  store.load(cacheDir);
  if (!store.wasRead()) return EditResult::Failed;
  bool isThere = false;
  if (store.count() == listed.count) {
    const auto written = store.change([&](const size_t index, Bookmark& bookmark, const StarAnchor&) {
      if (index != listed.index || bookmark != listed.bookmark) return BookmarkStore::Edit::None;
      isThere = true;
      if (name == nullptr) return BookmarkStore::Edit::Dropped;
      bookmark.name = name->substr(0, BookmarkStore::MAX_NAME_LENGTH);
      return BookmarkStore::Edit::Changed;
    });
    if (written == BookmarkStore::Written::No) return EditResult::Failed;
  }
  if (isThere) return EditResult::Done;
  LOG_INF("BKM", "The bookmarks in %s changed since they were listed", cacheDir.c_str());
  return EditResult::Changed;
}

}  // namespace

EditResult deleteBookmark(const std::string& cacheDir, const Listed& listed) {
  return rewrite(cacheDir, listed, nullptr);
}

EditResult renameBookmark(const std::string& cacheDir, const Listed& listed, const std::string& name) {
  return rewrite(cacheDir, listed, &name);
}

}  // namespace bookmark_file
