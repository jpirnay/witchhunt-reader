#include "FolderWalk.h"

#include <FsHelpers.h>
#include <HalStorage.h>
#include <HalSystem.h>
#include <Logging.h>
#include <Memory.h>

#include <cstdint>
#include <vector>

namespace FolderWalk {
namespace {

// Levels the walk holds before its stack of positions grows; a deeper tree still walks.
constexpr size_t RESERVED_LEVELS = 16;

void append(std::string& path, const char* name) {
  if (path.empty() || path.back() != '/') path += '/';
  path += name;
}

}  // namespace

bool eachFile(const std::string& dir, const FileVisitor visit, void* ctx, const FolderFilter enter) {
  {
    HalFile root = Storage.open(dir.c_str());
    if (!root || !root.isDirectory()) return false;
  }
  // Heap, not stack: the visitor runs below this frame.
  auto name = makeUniqueNoThrow<char[]>(FsHelpers::MAX_FILE_NAME_BYTES);
  if (!name) {
    LOG_ERR("FWK", "OOM: %u byte name buffer for %s", static_cast<unsigned>(FsHelpers::MAX_FILE_NAME_BYTES),
            dir.c_str());
    return false;
  }

  std::string path = dir;          // the folder being listed
  std::vector<uint32_t> resumeAt;  // for each folder above it, where its listing goes on
  resumeAt.reserve(RESERVED_LEVELS);
  uint32_t position = 0;  // where the listing of `path` starts
  bool whole = true;      // nothing left out so far
  while (true) {
    bool descended = false;
    HalFile folder = Storage.open(path.c_str());
    if (!folder || !folder.isDirectory() || !folder.seekSet(position)) {
      LOG_ERR("FWK", "Cannot list %s; what is below it is left out", path.c_str());
      whole = false;
    } else {
      for (HalFile entry = folder.openNextFile(); entry; entry = folder.openNextFile()) {
        HalSystem::feedWatchdog();
        entry.getName(name.get(), FsHelpers::MAX_FILE_NAME_BYTES);
        const bool isFolder = entry.isDirectory();
        entry.close();
        // A name the card does not give comes back empty, and "<folder>/" would be this folder again, for good.
        if (name[0] == '\0') {
          LOG_ERR("FWK", "Cannot name an entry of %s; it is left out", path.c_str());
          whole = false;
          continue;
        }
        if (isFolder) {
          const size_t folderEnd = path.size();
          append(path, name.get());
          if (enter != nullptr && !enter(path, ctx)) {
            path.resize(folderEnd);
            continue;
          }
          // This folder is closed below, and reopened here once the subfolder is done.
          resumeAt.push_back(static_cast<uint32_t>(folder.position()));
          position = 0;
          descended = true;
          break;
        }
        std::string file = path;
        append(file, name.get());
        if (!visit(file, ctx)) return false;
      }
      if (!descended && folder.listingCut()) {
        LOG_ERR("FWK", "The listing of %s broke off; the rest of it is left out", path.c_str());
        whole = false;
      }
    }
    if (folder) folder.close();
    if (descended) continue;
    if (resumeAt.empty()) return whole;
    const size_t parentEnd = path.rfind('/');
    path.resize(parentEnd == 0 ? 1 : parentEnd);  // a folder in "/" goes back to "/"
    position = resumeAt.back();
    resumeAt.pop_back();
  }
}

Removal removeTree(const std::string& dir, const RemovedVisitor removed, void* ctx) {
  std::string path = dir;  // the folder being emptied
  while (!path.empty() && path.back() == '/') path.pop_back();
  if (path.empty()) return Removal::Failed;  // the card's root
  const size_t top = path.size();
  // Heap, not stack: the visitor clears a book's cache below this frame.
  auto name = makeUniqueNoThrow<char[]>(FsHelpers::MAX_FILE_NAME_BYTES);
  if (!name) {
    LOG_ERR("FWK", "OOM: %u byte name buffer for %s", static_cast<unsigned>(FsHelpers::MAX_FILE_NAME_BYTES),
            path.c_str());
    return Removal::Failed;
  }

  bool entered = true;  // for the first time, not back from a subfolder
  while (true) {
    if (entered) {
      entered = false;
      // Before the files in it are touched: another name may have them.
      const HalStorage::FolderRemoval removal = Storage.removeFolder(path.c_str());
      if (removal == HalStorage::FolderRemoval::Failed) {
        LOG_ERR("FWK", "Cannot tell whose the files in %s are", path.c_str());
        return Removal::Failed;
      }
      if (removal == HalStorage::FolderRemoval::Removed) {
        if (path.size() == top) return Removal::Done;
        path.resize(path.rfind('/'));
        continue;
      }
    }
    {
      HalFile folder = Storage.open(path.c_str());
      if (!folder || !folder.isDirectory()) {
        LOG_ERR("FWK", "Cannot list %s to remove it", path.c_str());
        return Removal::Failed;
      }
      for (HalFile entry = folder.openNextFile(); entry; entry = folder.openNextFile()) {
        HalSystem::feedWatchdog();
        entry.getName(name.get(), FsHelpers::MAX_FILE_NAME_BYTES);
        const bool isFolder = entry.isDirectory();
        entry.close();
        // A name that did not fit comes back empty, and "<folder>/" would be the folder itself.
        if (name[0] == '\0') {
          LOG_ERR("FWK", "Cannot name an entry of %s", path.c_str());
          return Removal::Failed;
        }
        const size_t folderEnd = path.size();
        append(path, name.get());
        if (isFolder) {
          entered = true;
          break;
        }
        if (!Storage.remove(path.c_str())) {
          LOG_ERR("FWK", "Cannot remove %s", path.c_str());
          return Removal::Failed;
        }
        const bool goOn = removed(path, ctx);
        path.resize(folderEnd);
        if (!goOn) return Removal::More;
      }
    }  // closed before it is removed
    if (entered) continue;
    if (!Storage.rmdir(path.c_str())) {
      LOG_ERR("FWK", "Cannot remove the folder %s", path.c_str());
      return Removal::Failed;
    }
    if (path.size() == top) return Removal::Done;
    path.resize(path.rfind('/'));
  }
}

}  // namespace FolderWalk
