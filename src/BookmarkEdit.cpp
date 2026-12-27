#include "BookmarkEdit.h"

#include <Logging.h>

#include <algorithm>

#include "BookmarkFile.h"

namespace bookmark_file {
namespace {

// Writes the pictures behind the bookmarks (kPicturePages) one by one: a block says its length first, which is known
// when it ends.
class PictureWriter {
 public:
  explicit PictureWriter(FsFile& to) : to(to) {}

  bool write(const uint16_t star, const uint16_t picture, const uint16_t pictures) {
    if (length > UINT16_MAX - kPicturePageBytes && !finish()) return false;
    if (length == 0) {
      if (!writePod(to, kPicturePages)) return false;
      lengthAt = static_cast<uint32_t>(to.position());
      if (!writePod(to, uint16_t{0})) return false;
    }
    length += kPicturePageBytes;
    return writePod(to, star) && writePod(to, picture) && writePod(to, pictures);
  }

  bool finish() {
    if (length == 0) return true;
    const auto end = static_cast<uint32_t>(to.position());
    const bool ok = to.seekSet(lengthAt) && writePod(to, static_cast<uint16_t>(length)) && to.seekSet(end);
    length = 0;
    return ok;
  }

 private:
  FsFile& to;
  uint32_t lengthAt = 0;
  size_t length = 0;
};

// With a name the listed bookmark gets it, without one it goes.
EditResult rewrite(const std::string& cacheDir, const Listed& listed, const std::string* const name) {
  const std::string path = starsPath(cacheDir);
  size_t count = 0;
  bool isThere = false;
  if (!forEachStar(path, [&](const size_t i, const Bookmark& bookmark) {
        if (i == listed.index) isThere = bookmark == listed.bookmark;
        ++count;
        return true;
      })) {
    return EditResult::Failed;
  }
  if (!isThere || count != listed.count) {
    LOG_INF("BKM", "The bookmarks in %s changed since they were listed", path.c_str());
    return EditResult::Changed;
  }

  const bool saved = replaceFile("BKM", path, [&](FsFile& to) {
    StarReader from;
    if (from.open(path) != ReadResult::Ok) return false;
    bool ok = writePod(to, kStarsVersion) && writePod(to, static_cast<uint16_t>(name != nullptr ? count : count - 1));
    Bookmark bookmark{};
    StarAnchor anchor;
    for (size_t i = 0; ok && i < count; ++i) {
      if (from.next(bookmark, anchor) != ReadResult::Ok) return false;
      if (i == listed.index) {
        if (name == nullptr) continue;
        bookmark.name = *name;
      }
      ok = writeBookmark(to, bookmark) && writeStarAnchor(to, anchor);
    }
    PictureWriter writer(to);
    const ReadResult read = from.readPictures([&](const size_t star, const uint16_t picture, const uint16_t pictures) {
      if (name == nullptr && star == listed.index) return;
      // They name a bookmark by its place, which moves with one deleted before it.
      const size_t place = name == nullptr && star > listed.index ? star - 1 : star;
      ok = ok && writer.write(static_cast<uint16_t>(place), picture, pictures);
    });
    return ok && read != ReadResult::Unreadable && writer.finish();
  });
  if (!saved) LOG_ERR("BKM", "Failed to save %s", path.c_str());
  return saved ? EditResult::Done : EditResult::Failed;
}

}  // namespace

EditResult deleteBookmark(const std::string& cacheDir, const Listed& listed) {
  return rewrite(cacheDir, listed, nullptr);
}

EditResult renameBookmark(const std::string& cacheDir, const Listed& listed, const std::string& name) {
  return rewrite(cacheDir, listed, &name);
}

}  // namespace bookmark_file
