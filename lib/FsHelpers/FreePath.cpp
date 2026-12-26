#include "FreePath.h"

#include <HalStorage.h>

namespace FreePath {

std::string of(const std::string& path) {
  if (!Storage.exists(path.c_str())) return path;
  const size_t name = path.find_last_of('/') + 1;  // 0 without a folder
  const size_t dot = path.find_last_of('.');
  const size_t stem = dot == std::string::npos || dot < name ? path.size() : dot;
  for (int number = 1; number < 1000; ++number) {
    std::string candidate = path.substr(0, stem) + " (" + std::to_string(number) + ")" + path.substr(stem);
    if (!Storage.exists(candidate.c_str())) return candidate;
  }
  return {};
}

}  // namespace FreePath
