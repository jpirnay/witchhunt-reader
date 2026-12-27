#include "OpdsWayBack.h"

#include <HalStorage.h>
#include <HeapFit.h>
#include <Logging.h>

#include "OpdsScratch.h"

namespace {
constexpr char kTag[] = "OPDS";
}  // namespace

bool OpdsWayBack::push(const std::string& address) {
  HalFile file;
  const bool open = empty() ? Storage.openFileForWrite(kTag, OpdsScratch::kWayBack, file)
                            : Storage.openFileForUpdate(kTag, OpdsScratch::kWayBack, file) && file.seekSet(end_);
  if (!open) return false;
  const auto length = static_cast<uint32_t>(address.size());
  bool written = length == 0 || file.write(reinterpret_cast<const uint8_t*>(address.data()), length) == length;
  written = written && file.write(reinterpret_cast<const uint8_t*>(&length), sizeof(length)) == sizeof(length);
  if (!file.close() || !written) {
    LOG_ERR(kTag, "The card did not take a step of the way back");
    return false;
  }
  end_ += length + sizeof(length);
  return true;
}

bool OpdsWayBack::pop(std::string& address) {
  if (readLast(address)) return true;
  LOG_ERR(kTag, "The way back could not be read");
  address.clear();
  clear();
  return false;
}

bool OpdsWayBack::readLast(std::string& address) {
  HalFile file;
  uint32_t length = 0;
  if (end_ < sizeof(length) || !Storage.openFileForRead(kTag, OpdsScratch::kWayBack, file)) return false;
  const uint32_t lengthAt = end_ - sizeof(length);
  if (!file.seekSet(lengthAt) || file.read(&length, sizeof(length)) != static_cast<int>(sizeof(length)) ||
      length > lengthAt || !file.seekSet(lengthAt - length) || !heapHasBlockFor(length + 1u)) {
    return false;
  }
  address.resize(length);
  if (length > 0 && file.read(address.data(), length) != static_cast<int>(length)) return false;
  end_ = lengthAt - length;
  return true;
}
