#include "FileRespell.h"

#include <HalStorage.h>
#include <Logging.h>

#include <string>
#include <string_view>

#include "FileReplace.h"

namespace FileRespell {

bool isRespelling(const char* fromPath, const char* toPath) {
  const std::string_view from(fromPath);
  const std::string_view to(toPath);
  const size_t slash = to.rfind('/');
  if (from == to || slash == std::string_view::npos || from.rfind('/') != slash) return false;
  if (from.substr(0, slash) != to.substr(0, slash)) return false;
  // SdFat drops spaces before a name, and dots and spaces after it: the name would come out as it was, and what is kept
  // for the book would go to a path nothing opens.
  const std::string_view name = to.substr(slash + 1);
  if (name.empty() || name.front() == ' ' || name.back() == ' ' || name.back() == '.') return false;
  bool same = false;
  return Storage.exists(fromPath) && Storage.exists(toPath) && Storage.areSameFile(fromPath, toPath, same) && same;
}

bool respell(const char* fromPath, const char* toPath) {
  const std::string between = std::string(toPath) + kBetweenSuffix;
  if (Storage.exists(between.c_str())) {
    LOG_ERR("FRS", "Not renaming %s: %s is in the way", fromPath, between.c_str());
    return false;
  }
  const bool noted = FileReplace::noteAside(between.c_str(), fromPath);
  if (!Storage.rename(fromPath, between.c_str())) {
    LOG_ERR("FRS", "Could not rename %s", fromPath);
    if (noted) FileReplace::dropNote();
    return false;
  }
  if (Storage.rename(between.c_str(), toPath)) {
    if (noted) FileReplace::dropNote();
    return true;
  }
  if (Storage.rename(between.c_str(), fromPath)) {
    LOG_ERR("FRS", "Could not rename %s to %s; it has its old name back", fromPath, toPath);
    if (noted) FileReplace::dropNote();
  } else {
    // The note stays: FileReplace::recoverCutRename() tries again.
    LOG_ERR("FRS", "Could not rename %s to %s; it stays as %s", fromPath, toPath, between.c_str());
  }
  return false;
}

}  // namespace FileRespell
