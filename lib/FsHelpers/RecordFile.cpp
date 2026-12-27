#include "RecordFile.h"

#include <HalStorage.h>
#include <Logging.h>

#include <algorithm>

#include "FailedSaves.h"

namespace RecordFile {

bool write(const char* moduleName, const std::string& path, const uint8_t* record, const size_t size) {
  // O_CREAT without O_TRUNC: the old record stays until the new one is written over it.
  HalFile file = Storage.open(path.c_str(), O_RDWR | O_CREAT);
  if (!file) {
    LOG_ERR(moduleName, "Failed to open %s for writing", path.c_str());
    FailedSaves::note();
    return false;
  }
  // Shortened first: cut here the old record has lost its end, where the new one would have got the old one's.
  bool ok = file.fileSize64() <= size || file.truncate(size);
  ok = ok && file.seekSet(0) && file.write(record, size) == size;
  ok = file.close() && ok;
  if (!ok) {
    LOG_ERR(moduleName, "Failed to write %s", path.c_str());
    FailedSaves::note();
  }
  return ok;
}

Read read(const char* moduleName, const std::string& path, uint8_t* record, const size_t capacity, size_t& size) {
  size = 0;
  for (int attempt = 0; attempt < 2; ++attempt) {
    const HalStorage::Found found = Storage.lookUp(path.c_str());
    if (found == HalStorage::Found::No) return Read::None;
    HalFile file;
    if (found == HalStorage::Found::Unknown || !Storage.openFileForRead(moduleName, path, file)) continue;
    const auto want = static_cast<size_t>(std::min<uint64_t>(file.fileSize64(), capacity));
    if (want == 0) return Read::None;
    if (file.read(record, want) != static_cast<int>(want)) continue;
    size = want;
    return Read::Whole;
  }
  LOG_ERR(moduleName, "%s cannot be read: card error", path.c_str());
  return Read::Unread;
}

bool setAside(const char* moduleName, const std::string& path) {
  bool moved = false;
  bool taken = true;
  for (const char* const suffix : {".unread", ".unread2", ".unread3"}) {
    const std::string aside = path + suffix;
    const HalStorage::Found found = Storage.lookUp(aside.c_str());
    if (found == HalStorage::Found::Yes) continue;
    moved = found == HalStorage::Found::No && Storage.rename(path.c_str(), aside.c_str());
    taken = false;
    break;
  }
  if (taken) moved = Storage.remove(path.c_str());
  LOG_ERR(moduleName, "%s cannot be read%s", path.c_str(), moved ? ": a new one is started" : ", nor moved");
  return moved;
}

}  // namespace RecordFile
