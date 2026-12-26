#include "SleepBmp.h"

#include <HalStorage.h>

namespace SleepBmp {
namespace {
constexpr char kBackupPath[] = "/sleep.bmp.bak";
}  // namespace

bool replaceFromTemp() {
  const bool hadExistingTarget = Storage.exists(kPath);
  bool movedExistingToBackup = false;

  if (Storage.exists(kBackupPath)) {
    Storage.remove(kBackupPath);
  }

  if (hadExistingTarget) {
    movedExistingToBackup = Storage.rename(kPath, kBackupPath);
    if (!movedExistingToBackup) {
      return false;
    }
  }

  if (Storage.rename(kTempPath, kPath)) {
    if (movedExistingToBackup) {
      Storage.remove(kBackupPath);
    }
    return true;
  }

  if (movedExistingToBackup) {
    Storage.rename(kBackupPath, kPath);
  }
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
