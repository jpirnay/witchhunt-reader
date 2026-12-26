#include "FileReplace.h"

#include <HalStorage.h>
#include <Logging.h>

#include <string>

namespace FileReplace {
namespace {

// The handle closes on return, before anything is renamed.
bool isFolder(const char* path) {
  HalFile file = Storage.open(path);
  return file && file.isDirectory();
}

// Renames `destPath` to `aside`, which must be free, and `fromPath` to `destPath`. When the second fails the old
// file goes back.
bool swapIn(const char* fromPath, const char* destPath, const std::string& aside) {
  if (!Storage.rename(destPath, aside.c_str())) {
    LOG_ERR("FRP", "Not replacing %s: it could not be set aside", destPath);
    return false;
  }
  if (Storage.rename(fromPath, destPath)) return true;
  if (Storage.rename(aside.c_str(), destPath)) {
    LOG_ERR("FRP", "Could not move %s to %s; the old file is back", fromPath, destPath);
  } else {
    LOG_ERR("FRP", "Could not move %s to %s; the old file stays as %s", fromPath, destPath, aside.c_str());
  }
  return false;
}

}  // namespace

bool replace(const char* fromPath, const char* destPath) {
  if (!Storage.exists(destPath)) return Storage.rename(fromPath, destPath);
  if (isFolder(destPath)) {
    LOG_ERR("FRP", "Not replacing %s: it is a folder", destPath);
    return false;
  }

  const std::string aside = std::string(destPath) + kAsideSuffix;
  if (Storage.exists(aside.c_str())) {
    LOG_ERR("FRP", "Not replacing %s: %s is in the way", destPath, aside.c_str());
    return false;
  }
  if (!swapIn(fromPath, destPath, aside)) return false;
  if (!Storage.remove(aside.c_str())) {
    LOG_ERR("FRP", "Replaced %s; the old file stays as %s", destPath, aside.c_str());
  }
  return true;
}

bool replaceKeeping(const char* fromPath, const char* destPath, std::string& kept) {
  const std::string first = std::string(destPath) + ".bak";
  kept = first;
  for (unsigned n = 2; Storage.exists(kept.c_str()); ++n) kept = first + std::to_string(n);
  return swapIn(fromPath, destPath, kept);
}

bool recover(const char* path) {
  const std::string aside = std::string(path) + kAsideSuffix;
  if (!Storage.exists(aside.c_str())) return false;
  if (Storage.exists(path)) {
    Storage.remove(aside.c_str());
    return false;
  }
  if (!Storage.rename(aside.c_str(), path)) {
    LOG_ERR("FRP", "Could not put %s back", aside.c_str());
    return false;
  }
  LOG_INF("FRP", "%s is back, from a replace that was cut short", path);
  return true;
}

bool isMissing(const char* path) {
  using Found = HalStorage::Found;
  return Storage.lookUp(path) == Found::No && Storage.lookUp((std::string(path) + kAsideSuffix).c_str()) == Found::No;
}

bool removeOwn(const char* path) {
  using Found = HalStorage::Found;
  const auto gone = [](const char* file) {
    const Found found = Storage.lookUp(file);
    return found == Found::No || (found == Found::Yes && Storage.remove(file));
  };
  // The one set aside first: removed last, it would come back after a cut between the two.
  return gone((std::string(path) + kAsideSuffix).c_str()) && gone(path);
}

bool replaceOwn(const char* fromPath, const char* destPath) {
  recover(destPath);
  return replace(fromPath, destPath);
}

}  // namespace FileReplace
