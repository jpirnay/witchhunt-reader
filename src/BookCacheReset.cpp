#include "BookCacheReset.h"

#include <Arduino.h>
#include <BookSession.h>
#include <FileReplace.h>
#include <FsHelpers.h>
#include <HalStorage.h>
#include <Logging.h>
#include <Memory.h>

#include <cstring>
#include <string_view>

#include "BookRelocation.h"

namespace {

// A cover sidecar was written or removed: the book's thumbnails were drawn from the old cover. They
// are rebuilt only when the sidecar is newer than them, which a reader without a set clock cannot
// tell, and the single-height thumb_<H>.bmp some Home themes draw is never compared at all
// (docs/sidecar-files.md). Deleting them makes every view draw the new cover.
void dropThumbnailsForCover(const std::string& imagePath) {
  static constexpr const char* kCoverExtensions[] = {".jpg", ".jpeg", ".png", ".bmp"};
  static constexpr const char* kBookExtensions[] = {".epub", ".xtc", ".xtch", ".txt", ".md"};
  const char* coverExt = nullptr;
  for (const char* ext : kCoverExtensions) {
    if (FsHelpers::checkFileExtension(std::string_view(imagePath), ext)) coverExt = ext;
  }
  if (coverExt == nullptr) return;
  const std::string base = imagePath.substr(0, imagePath.size() - strlen(coverExt));

  for (const char* bookExt : kBookExtensions) {
    const std::string bookPath = base + bookExt;
    if (!Storage.exists(bookPath.c_str())) continue;
    const std::string cacheDir = BookRelocation::cacheDirFor(bookPath);
    FsFile dir = Storage.open(cacheDir.c_str());
    if (!dir || !dir.isDirectory()) {
      if (dir) dir.close();
      continue;
    }
    [[maybe_unused]] unsigned dropped = 0;
    char name[64];
    // Removed as they are listed, as BookCache::clear() does it: no list of them, and one that stays holds up no other.
    for (FsFile entry = dir.openNextFile(); entry; entry = dir.openNextFile()) {
      entry.getName(name, sizeof(name));
      entry.close();
      const size_t len = strlen(name);
      const bool thumb = strncmp(name, "thumb_", 6) == 0 && len > 4 && strcmp(name + len - 4, ".bmp") == 0;
      if (!thumb && strcmp(name, "cover.bmp") != 0) continue;
      const std::string file = cacheDir + "/" + name;
      if (Storage.remove(file.c_str())) {
        dropped++;
      } else {
        LOG_ERR("BCR", "Failed to remove %s", file.c_str());
      }
    }
    dir.close();
    LOG_DBG("BCR", "New cover for %s: dropped %u cached cover images", bookPath.c_str(), dropped);
  }
}

}  // namespace

void clearBookCacheIfNeeded(const std::string& path, const BookCache::Keep keep, const BookCache::Removal removal) {
  dropThumbnailsForCover(path);
  // Empty for a file that is not a book. The cache folder as each reader names it, and the clear
  // every cache clear goes through (BookCache): what Epub::clearCache() and Xtc::clearCache() do,
  // and for TXT and Markdown the reading state is kept when asked, as for the others.
  const std::string cacheDir = BookRelocation::cacheDirFor(path);
  if (cacheDir.empty()) return;
  // A protected book's protection stays registered under its path, holding the manifest in this folder, until the book
  // is closed: closed first, as Epub::clearCache() does. Nothing is registered for any other book.
  book_protection::closeBook(path);
  if (BookCache::clear(cacheDir, keep, /*keepCovers=*/false, removal)) {
    LOG_DBG("BCR", "Cleared the cache of %s", path.c_str());
  } else {
    LOG_ERR("BCR", "Could not clear the cache of %s", path.c_str());
  }
}

std::string spellingOnCard(const std::string& path) {
  HalFile file = Storage.open(path.c_str());
  if (!file) return {};
  const auto name = makeUniqueNoThrow<char[]>(FsHelpers::MAX_FILE_NAME_BYTES);
  if (!name || file.getName(name.get(), FsHelpers::MAX_FILE_NAME_BYTES) == 0) return {};
  return path.substr(0, path.rfind('/') + 1) + name.get();
}

void bookRespelled(const std::string& before, const std::string& path) {
  if (!before.empty() && before != path) BookRelocation::bookMoved(before, path);
}

bool replaceBookFile(const std::string& fromPath, const std::string& destPath) {
  const std::string before = spellingOnCard(destPath);
  if (!FileReplace::replace(fromPath.c_str(), destPath.c_str())) return false;
  bookRespelled(before, destPath);
  return true;
}

bool removeWithBookCaches(const std::string& path, const BookCache::Removal removal) {
  bool isFolder;
  {
    HalFile item = Storage.open(path.c_str());
    if (!item) {
      LOG_ERR("BCR", "Failed to open for removal: %s", path.c_str());
      return false;
    }
    isFolder = item.isDirectory();
  }  // closed before it is removed
  if (isFolder) return removeFolderWithBookCaches(path, 0, removal) == FolderWalk::Removal::Done;
  if (!Storage.remove(path.c_str())) return false;
  clearBookCacheIfNeeded(path, BookCache::Keep::Nothing, removal);
  return true;
}

FolderWalk::Removal removeFolderWithBookCaches(const std::string& path, const uint32_t budgetMs,
                                               const BookCache::Removal removal) {
  struct Run {
    uint32_t start;
    uint32_t budgetMs;
    BookCache::Removal removal;
  } run{static_cast<uint32_t>(millis()), budgetMs, removal};
  return FolderWalk::removeTree(
      path,
      [](const std::string& file, void* ctx) {
        const auto& r = *static_cast<const Run*>(ctx);
        clearBookCacheIfNeeded(file, BookCache::Keep::Nothing, r.removal);  // the reading state goes with the book
        return r.budgetMs == 0 || static_cast<uint32_t>(millis()) - r.start < r.budgetMs;
      },
      &run);
}
