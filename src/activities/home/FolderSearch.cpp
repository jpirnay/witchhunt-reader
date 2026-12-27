#include "FolderSearch.h"

#include <FsHelpers.h>
#include <HalStorage.h>
#include <Memory.h>

#include <vector>

namespace FolderSearch {

namespace {

int knownOf(const Rules& rules, const std::string& path) {
  return rules.known != nullptr ? rules.known(rules.user, path) : -1;
}

// The walk below `top`, which the caller opened and keeps.
bool walk(HalFile& top, const std::string& topPath, const Rules& rules) {
  struct Level {
    HalFile owned;  // a folder entered below the top; the top level's stays the caller's
    std::string path;
    bool complete = true;  // nothing below was cut off by maxDepth
  };
  std::vector<Level> levels;
  levels.reserve(static_cast<size_t>(rules.maxDepth) + 1);  // references into it stay valid while it grows
  top.rewindDirectory();
  levels.push_back(Level{HalFile(), topPath});
  const auto dirOf = [&top, &levels](Level& level) -> HalFile& {
    return &level == &levels.front() ? top : level.owned;
  };

  const auto nameBuffer = makeUniqueNoThrow<char[]>(FsHelpers::MAX_FILE_NAME_BYTES);
  if (!nameBuffer) return false;
  char* const name = nameBuffer.get();
  while (true) {
    if (rules.stop != nullptr && rules.stop(rules.user)) return true;  // the levels close their directories
    Level& level = levels.back();
    auto entry = dirOf(level).openNextFile();
    if (!entry) {
      if (dirOf(level).listingCut()) return true;  // a card error: what it holds is not known
      if (levels.size() > 1) level.owned.close();
      const bool complete = level.complete;
      if (complete && rules.foundNone != nullptr) rules.foundNone(rules.user, level.path);
      levels.pop_back();
      if (levels.empty()) return false;
      levels.back().complete = levels.back().complete && complete;
      continue;
    }
    entry.getName(name, FsHelpers::MAX_FILE_NAME_BYTES);
    if (rules.listable != nullptr && !rules.listable(name)) continue;
    if (!entry.isDirectory()) {
      if (rules.wanted == nullptr || !rules.wanted(name)) continue;
      if (rules.found != nullptr) rules.found(rules.user, level.path, name, entry);
      return true;
    }
    std::string path = level.path;
    if (path.empty() || path.back() != '/') path += '/';
    path += name;
    if (const int known = knownOf(rules, path); known >= 0) {
      if (known > 0) return true;
      continue;
    }
    if (static_cast<int>(levels.size()) > rules.maxDepth) {
      level.complete = false;
      continue;
    }
    // The entry already is this folder. Opening it by path would search its parent from the first
    // entry, which in a folder of 1,800 subfolders costs 27 ms each.
    entry.rewindDirectory();
    levels.push_back(Level{std::move(entry), std::move(path)});
  }
}

}  // namespace

bool anyBelow(const std::string& dirPath, const Rules& rules) {
  if (const int known = knownOf(rules, dirPath); known >= 0) return known > 0;
  auto root = Storage.open(dirPath.c_str());
  if (!root || !root.isDirectory()) return false;
  return walk(root, dirPath, rules);
}

bool anyBelow(HalFile& dir, const std::string& dirPath, const Rules& rules) {
  if (const int known = knownOf(rules, dirPath); known >= 0) return known > 0;
  return walk(dir, dirPath, rules);
}

}  // namespace FolderSearch
