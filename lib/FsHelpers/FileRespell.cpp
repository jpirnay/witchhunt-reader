#include "FileRespell.h"

#include <HalStorage.h>
#include <Logging.h>

#include <string>
#include <string_view>

#include "ProtectedPaths.h"

namespace FileRespell {

namespace {

// Whoever writes the note has the next boot rename a file for them.
static_assert(std::string_view(kNotePath) == ProtectedPaths::FIRMWARE_ONLY_FILES[0],
              "the web server and WebDAV must refuse the rename note");

// Longer than two paths can be: such a note is none of ours.
constexpr size_t kMaxNoteBytes = 2048;

void removeNote() {
  if (Storage.exists(kNotePath) && !Storage.remove(kNotePath)) {
    LOG_ERR("FRS", "Could not remove %s", kNotePath);
  }
}

// Without its note a rename is only less safe against a cut, so nothing is refused for want of one.
void writeNote(const char* fromPath, const char* toPath) {
  const std::string text = std::string(fromPath) + "\n" + toPath + "\n";
  size_t written = 0;
  HalFile file;
  if (Storage.openFileForWrite("FRS", kNotePath, file)) {
    written = file.write(reinterpret_cast<const uint8_t*>(text.data()), text.size());
    file.close();
  }
  if (written == text.size()) return;
  LOG_ERR("FRS", "No note of the rename of %s", fromPath);
  removeNote();
}

// False for a note cut short, whose rename never began: each path has to end with its line.
bool readNote(std::string& fromPath, std::string& toPath) {
  HalFile file;
  if (!Storage.openFileForRead("FRS", kNotePath, file)) return false;
  const size_t size = file.fileSize();
  if (size == 0 || size > kMaxNoteBytes) return false;
  std::string text(size, '\0');
  if (file.read(text.data(), size) != static_cast<int>(size)) return false;
  const size_t first = text.find('\n');
  if (first == std::string::npos || first + 1 == size || text.back() != '\n') return false;
  fromPath = text.substr(0, first);
  toPath = text.substr(first + 1, size - first - 2);
  return true;
}

}  // namespace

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
  writeNote(fromPath, toPath);
  if (!Storage.rename(fromPath, between.c_str())) {
    LOG_ERR("FRS", "Could not rename %s", fromPath);
    removeNote();
    return false;
  }
  if (Storage.rename(between.c_str(), toPath)) {
    removeNote();
    return true;
  }
  if (Storage.rename(between.c_str(), fromPath)) {
    LOG_ERR("FRS", "Could not rename %s to %s; it has its old name back", fromPath, toPath);
    removeNote();
  } else {
    // The note stays: recoverCutRename() tries again.
    LOG_ERR("FRS", "Could not rename %s to %s; it stays as %s", fromPath, toPath, between.c_str());
  }
  return false;
}

void recoverCutRename() {
  if (!Storage.exists(kNotePath)) return;
  std::string fromPath;
  std::string toPath;
  if (readNote(fromPath, toPath)) {
    const std::string between = toPath + kBetweenSuffix;
    if (Storage.exists(between.c_str())) {
      if (!Storage.rename(between.c_str(), fromPath.c_str())) {
        LOG_ERR("FRS", "Could not give %s its name %s back", between.c_str(), fromPath.c_str());
        return;
      }
      LOG_INF("FRS", "%s has its name back, from a rename that was cut short", fromPath.c_str());
    }
  }
  removeNote();
}

}  // namespace FileRespell
