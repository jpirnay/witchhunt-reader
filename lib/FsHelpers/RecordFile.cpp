#include "RecordFile.h"

#include <HalStorage.h>
#include <Logging.h>

namespace RecordFile {

bool write(const char* moduleName, const std::string& path, const uint8_t* record, const size_t size) {
  // O_CREAT without O_TRUNC: the old record stays until the new one is written over it.
  HalFile file = Storage.open(path.c_str(), O_RDWR | O_CREAT);
  if (!file) {
    LOG_ERR(moduleName, "Failed to open %s for writing", path.c_str());
    return false;
  }
  // Shortened first: cut here the old record has lost its end, where the new one would have got the old one's.
  bool ok = file.fileSize64() <= size || file.truncate(size);
  ok = ok && file.seekSet(0) && file.write(record, size) == size;
  ok = file.close() && ok;
  if (!ok) LOG_ERR(moduleName, "Failed to write %s", path.c_str());
  return ok;
}

}  // namespace RecordFile
