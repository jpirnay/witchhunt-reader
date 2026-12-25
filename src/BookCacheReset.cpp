#include "BookCacheReset.h"

#include <BookSession.h>
#include <FsHelpers.h>
#include <HalStorage.h>
#include <HalSystem.h>
#include <Logging.h>
#include <Memory.h>

#include <cstring>
#include <string_view>
#include <utility>
#include <vector>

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
    std::vector<std::string> stale;
    char name[64];
    for (FsFile entry = dir.openNextFile(); entry; entry = dir.openNextFile()) {
      entry.getName(name, sizeof(name));
      entry.close();
      const size_t len = strlen(name);
      const bool thumb = strncmp(name, "thumb_", 6) == 0 && len > 4 && strcmp(name + len - 4, ".bmp") == 0;
      if (thumb || strcmp(name, "cover.bmp") == 0) stale.emplace_back(cacheDir + "/" + name);
    }
    dir.close();
    for (const std::string& file : stale) Storage.remove(file.c_str());
    LOG_DBG("BCR", "New cover for %s: dropped %u cached cover images", bookPath.c_str(),
            static_cast<unsigned>(stale.size()));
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

// Iterative post-order traversal: clear book caches then delete files/dirs.
// Adapted from upstream PR #1892 (WuTofu) to handle our EPUB+XTC cache clearing.
bool removeWithBookCaches(const std::string& fullPath, const BookCache::Removal removal) {
  auto file = Storage.open(fullPath.c_str());
  if (!file) {
    LOG_ERR("BCR", "Failed to open for removal: %s", fullPath.c_str());
    return false;
  }
  if (!file.isDirectory()) {
    file.close();
    if (!Storage.remove(fullPath.c_str())) return false;
    clearBookCacheIfNeeded(fullPath, BookCache::Keep::Nothing, removal);
    return true;
  }
  file.close();

  const auto nameBuffer = makeUniqueNoThrow<char[]>(FsHelpers::MAX_FILE_NAME_BYTES);
  if (!nameBuffer) {
    LOG_ERR("BCR", "OOM: name buffer for %s", fullPath.c_str());
    return false;
  }
  char* const nameBuf = nameBuffer.get();

  // Stack of (path, postOrder): postOrder=true means rmdir this path after its children.
  std::vector<std::pair<std::string, bool>> stack;
  stack.reserve(16);
  stack.push_back({fullPath, false});

  while (!stack.empty()) {
    auto [currentPath, postOrder] = std::move(stack.back());
    stack.pop_back();

    if (postOrder) {
      if (!Storage.rmdir(currentPath.c_str())) {
        LOG_ERR("BCR", "Failed to rmdir: %s", currentPath.c_str());
        return false;
      }
      continue;
    }

    auto dir = Storage.open(currentPath.c_str());
    if (!dir || !dir.isDirectory()) {
      LOG_ERR("BCR", "Failed to open dir: %s", currentPath.c_str());
      return false;
    }

    stack.push_back({currentPath, true});

    dir.rewindDirectory();
    for (auto entry = dir.openNextFile(); entry; entry = dir.openNextFile()) {
      HalSystem::feedWatchdog();
      entry.getName(nameBuf, FsHelpers::MAX_FILE_NAME_BYTES);
      if (strcmp(nameBuf, ".") == 0 || strcmp(nameBuf, "..") == 0) continue;
      std::string entryPath = currentPath;
      if (entryPath.back() != '/') entryPath += '/';
      entryPath += nameBuf;
      const bool isDir = entry.isDirectory();
      entry.close();
      if (isDir) {
        stack.push_back({std::move(entryPath), false});
      } else {
        if (!Storage.remove(entryPath.c_str())) {
          LOG_ERR("BCR", "Failed to remove file: %s", entryPath.c_str());
          dir.close();
          return false;
        }
        clearBookCacheIfNeeded(entryPath, BookCache::Keep::Nothing, removal);
      }
    }
    dir.close();
  }
  return true;
}
