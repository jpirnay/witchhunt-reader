#include "FreePath.h"

#include <HalStorage.h>
#include <Logging.h>

namespace FreePath {

std::string numbered(const std::string& path, const int number) {
  if (number == 0) return path;
  const size_t name = path.find_last_of('/') + 1;  // 0 without a folder
  const size_t dot = path.find_last_of('.');
  const size_t stem = dot == std::string::npos || dot < name ? path.size() : dot;
  return path.substr(0, stem) + " (" + std::to_string(number) + ")" + path.substr(stem);
}

std::string of(const std::string& path) {
  for (int number = 0; number <= kLastNumber; ++number) {
    std::string candidate = numbered(path, number);
    switch (Storage.lookUp(candidate.c_str())) {
      case HalStorage::Found::No:
        return candidate;
      case HalStorage::Found::Yes:
        break;
      case HalStorage::Found::Unknown:
        LOG_ERR("FPA", "The card gave an error for %s", candidate.c_str());
        return {};
    }
  }
  return {};
}

}  // namespace FreePath
