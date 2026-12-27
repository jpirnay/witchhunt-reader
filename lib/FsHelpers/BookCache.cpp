#include "BookCache.h"

#include <Arduino.h>
#include <CacheCipherFile.h>
#include <HalStorage.h>
#include <HalSystem.h>
#include <Logging.h>

#include "FileReplace.h"
#include "FsHelpers.h"

namespace BookCache {

namespace {

// Moves the folder at `path` (a book's cache folder or one in it) to the set-aside folder of `cacheRoot`.
bool setAside(const std::string& cacheRoot, const std::string& path) {
  const std::string folder = cacheRoot + "/" + kSetAsideFolder;
  if (!Storage.ensureDirectoryExists(folder.c_str())) return false;
  // "epub_123/spines" becomes "epub_123.spines"; numbered when an earlier one still waits there.
  std::string name = path.substr(cacheRoot.size() + 1);
  for (char& c : name) {
    if (c == '/') c = '.';
  }
  constexpr int kMaxSameName = 50;
  for (int n = 0; n < kMaxSameName; ++n) {
    const std::string target = folder + "/" + name + (n > 0 ? "." + std::to_string(n) : "");
    if (!Storage.exists(target.c_str())) return Storage.rename(path.c_str(), target.c_str());
  }
  return false;
}

// A folder that cannot be set aside is deleted at once: slow is better than stale.
bool removeFolder(const std::string& cacheRoot, const std::string& path, const Removal removal) {
  if (removal == Removal::SetAside && setAside(cacheRoot, path)) return true;
  return Storage.removeDir(path.c_str());
}

Sweep sweepFolder(const std::string& path, const unsigned long startMs, const unsigned long budgetMs) {
  // Before the files in it are touched: another name may have them.
  const HalStorage::FolderRemoval removal = Storage.removeFolder(path.c_str());
  if (removal != HalStorage::FolderRemoval::NotEmpty) {
    return removal == HalStorage::FolderRemoval::Removed ? Sweep::Done : Sweep::Failed;
  }
  HalFile folder = Storage.open(path.c_str());
  if (!folder || !folder.isDirectory()) return Sweep::Failed;
  char name[128];
  for (HalFile entry = folder.openNextFile(); entry; entry = folder.openNextFile()) {
    HalSystem::feedWatchdog();
    // An empty name (one too long for the buffer) would name this folder again.
    if (entry.getName(name, sizeof(name)) == 0) return Sweep::Failed;
    const bool isDir = entry.isDirectory();
    entry.close();
    const std::string child = path + "/" + name;
    if (isDir) {
      const Sweep inner = sweepFolder(child, startMs, budgetMs);
      if (inner != Sweep::Done) return inner;
    } else if (!Storage.remove(child.c_str())) {
      LOG_ERR("BKC", "Failed to remove %s", child.c_str());
      return Sweep::Failed;
    }
    if (millis() - startMs >= budgetMs) return Sweep::More;
  }
  folder.close();
  return Storage.rmdir(path.c_str()) ? Sweep::Done : Sweep::Failed;
}

// What a file's name was before the firmware set it aside: the old one while a new one moves in, and alone after a save
// that was cut there (the next load puts it back), or a record the card would not give (RecordFile::setAside()).
std::string_view nameBeforeSetAside(const std::string_view name) {
  constexpr std::string_view kAside = FileReplace::kAsideSuffix;
  if (name.size() > kAside.size() && name.substr(name.size() - kAside.size()) == kAside) {
    return name.substr(0, name.size() - kAside.size());
  }
  return name.substr(0, name.find(".unread"));
}

}  // namespace

// kosync_push.bin says which record on the sync server is this reader's own: without it, a reader who went back in the
// book is thrown forward to that record at the next sync.
bool isReadingState(const std::string_view fileName) {
  const std::string_view name = nameBeforeSetAside(fileName);
  return name == "progress.bin" || name == "linkstack.bin" || name == "bookmarks.bin" || name == "kosync_push.bin" ||
         name == "koreader_syncmethod.txt" || name == "overrides.bin" || name == "index.bin" ||
         name == kPlainStateFolder;
}

bool isCoverImage(const std::string_view name) {
  // cover.img is the cover image as the book stores it, before it is converted to a BMP.
  return FsHelpers::hasBmpExtension(name) || name == "cover.img";
}

bool clear(const std::string& cacheDir, const Keep keep, const bool keepCovers, const Removal removal) {
  switch (Storage.lookUp(cacheDir.c_str())) {
    case HalStorage::Found::Yes:
      break;
    case HalStorage::Found::No:
      return true;
    case HalStorage::Found::Unknown:
      LOG_ERR("BKC", "%s: the card does not say whether it is there", cacheDir.c_str());
      return false;
  }
  const std::string cacheRoot = cacheDir.substr(0, cacheDir.find_last_of('/'));

  if (keep == Keep::Nothing && !keepCovers) {
    if (removeFolder(cacheRoot, cacheDir, removal)) return true;
    LOG_ERR("BKC", "Failed to remove %s", cacheDir.c_str());
    return false;
  }

  HalFile dir = Storage.open(cacheDir.c_str());
  if (!dir || !dir.isDirectory()) {
    LOG_ERR("BKC", "Failed to open %s for a selective clear", cacheDir.c_str());
    if (dir) dir.close();
    return false;
  }

  // Not asked whether this folder has another name since a cut rename (HalStorage::removeFolder()): that would be the
  // same book's, moved, and what goes here is made again at its next open or is what the reader asked to forget.
  char name[128];
  bool allRemoved = true;
  bool anyKept = false;
  bool marked = false;
  for (HalFile entry = dir.openNextFile(); entry; entry = dir.openNextFile()) {
    HalSystem::feedWatchdog();
    entry.getName(name, sizeof(name));
    const bool isDir = entry.isDirectory();
    entry.close();
    if ((keep == Keep::ReadingState && isReadingState(name)) || (keepCovers && isCoverImage(name))) {
      anyKept = true;
      continue;
    }
    // A protected book's folder is enciphered under its marker's salt, and so is every file kept here. Without the
    // marker they read as noise, which the book's next open takes for an older cache's reading state and enciphers
    // once more under a new salt (book_protection::encipherCache): the position and the bookmarks lost for good. It
    // stays while anything else does; with nothing else kept it goes with the folder below.
    if (std::string_view(name) == cache_cipher::kMarkerName) {
      marked = true;
      continue;
    }
    // A subdirectory (spines/, img/, fonts/) goes as a whole: a plain file remove refuses one.
    const std::string path = cacheDir + "/" + name;
    if (!(isDir ? removeFolder(cacheRoot, path, removal) : Storage.remove(path.c_str()))) {
      LOG_ERR("BKC", "Failed to remove %s", path.c_str());
      allRemoved = false;
    }
  }
  // Cut short, the listing says nothing about what is behind the cut: position and bookmarks may be.
  if (dir.listingCut()) {
    LOG_ERR("BKC", "%s: its listing was cut short, not all of it is cleared", cacheDir.c_str());
    allRemoved = false;
  }
  dir.close();

  // A book never opened has no reading state, and a folder with nothing in it is no use to keep. rmdir(), which refuses
  // a folder that holds something: what is in it now is what the listing did not name.
  if (!anyKept && allRemoved &&
      !((!marked || Storage.remove((cacheDir + "/" + cache_cipher::kMarkerName).c_str())) &&
        Storage.rmdir(cacheDir.c_str()))) {
    LOG_ERR("BKC", "Failed to remove %s", cacheDir.c_str());
    allRemoved = false;
  }
  return allRemoved;
}

Sweep sweepSetAside(const std::string& cacheRoot, const unsigned long budgetMs) {
  const std::string folder = cacheRoot + "/" + kSetAsideFolder;
  if (Storage.lookUp(folder.c_str()) == HalStorage::Found::No) return Sweep::Done;
  return sweepFolder(folder, millis(), budgetMs);
}

}  // namespace BookCache
