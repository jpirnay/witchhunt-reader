#include "SleepBmp.h"

#include <HalStorage.h>

namespace SleepBmp {

bool recover() {
  if (!Storage.exists(kAsidePath)) return false;
  if (!Storage.exists(kPath)) return Storage.rename(kAsidePath, kPath);
  Storage.remove(kAsidePath);
  return false;
}

bool replaceFromTemp() {
  recover();
  if (!Storage.exists(kPath)) return Storage.rename(kTempPath, kPath);
  if (!Storage.rename(kPath, kAsidePath)) return false;
  if (Storage.rename(kTempPath, kPath)) {
    Storage.remove(kAsidePath);
    return true;
  }
  Storage.rename(kAsidePath, kPath);
  return false;
}

bool setFrom(const std::string& path) {
  if (path == kPath) return true;
  // Never straight onto kPath: opening it for the copy empties it, so a copy that failed left no picture at all. That
  // may be the picture copied, too: "/Sleep.bmp" is the same file to the card.
  if (Storage.copyFile("BMP", path, kTempPath) && replaceFromTemp()) return true;
  if (Storage.exists(kTempPath)) Storage.remove(kTempPath);
  return false;
}

}  // namespace SleepBmp
