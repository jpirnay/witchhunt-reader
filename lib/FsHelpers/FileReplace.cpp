#include "FileReplace.h"

#include <HalStorage.h>
#include <Logging.h>

#include <string>
#include <string_view>

#include "ProtectedPaths.h"

namespace FileReplace {
namespace {

// Whoever writes the note has the next boot rename a file for them, and remove one.
static_assert(std::string_view(kNotePath) == ProtectedPaths::FIRMWARE_ONLY_FILES[0],
              "the web server and WebDAV must refuse the rename note");

// A file in a folder, both with names as long as FAT takes them (255 characters, three bytes each), three times. No
// longer note is written, and one that is there is none of ours.
constexpr size_t kMaxNoteBytes = 6144;

enum class Note : uint8_t {
  Whole,
  Cut,         // the power went while it was written, so its rename never began
  Unreadable,  // the card did not give it
};

// The note's first `count` lines. Each path has to end with its line.
Note readNote(std::string* const lines, const size_t count) {
  HalFile file;
  if (!Storage.openFileForRead("FRP", kNotePath, file)) return Note::Unreadable;
  const size_t size = file.fileSize();
  if (size == 0 || size > kMaxNoteBytes) return Note::Cut;
  std::string text(size, '\0');
  if (file.read(text.data(), size) != static_cast<int>(size)) return Note::Unreadable;
  size_t at = 0;
  for (size_t i = 0; i < count; ++i) {
    const size_t end = text.find('\n', at);
    if (end == std::string::npos) return Note::Cut;
    lines[i] = text.substr(at, end - at);
    at = end + 1;
  }
  return at == size && !lines[0].empty() && !lines[1].empty() ? Note::Whole : Note::Cut;
}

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
  const bool noted = noteAside(kept.c_str(), destPath, fromPath);
  const bool replaced = swapIn(fromPath, destPath, kept);
  // Neither the new file nor the old one there: the note stays, and recoverCutRename() tries again.
  if (noted && Storage.exists(destPath)) dropNote();
  return replaced;
}

bool noteAside(const char* aside, const char* path, const char* incoming) {
  recoverCutRename();
  if (Storage.lookUp(kNotePath) != HalStorage::Found::No) {
    LOG_ERR("FRP", "No note of the rename of %s: an earlier one is still needed", path);
    return false;
  }
  const std::string text = std::string(aside) + "\n" + path + "\n" + incoming + "\n";
  size_t written = 0;
  HalFile file;
  if (text.size() <= kMaxNoteBytes && Storage.openFileForWrite("FRP", kNotePath, file)) {
    written = file.write(reinterpret_cast<const uint8_t*>(text.data()), text.size());
    file.close();
  }
  if (written == text.size()) return true;
  LOG_ERR("FRP", "No note of the rename of %s", path);
  dropNote();
  return false;
}

void dropNote() {
  if (Storage.exists(kNotePath) && !Storage.remove(kNotePath)) {
    LOG_ERR("FRP", "Could not remove %s", kNotePath);
  }
}

void recoverCutRename() {
  using Found = HalStorage::Found;
  if (Storage.lookUp(kNotePath) != Found::Yes) return;
  std::string lines[3];
  const auto& [aside, path, incoming] = lines;
  const Note note = readNote(lines, 3);
  const Found setAside = note == Note::Whole ? Storage.lookUp(aside.c_str()) : Found::No;
  const Found inPlace = note == Note::Whole ? Storage.lookUp(path.c_str()) : Found::No;
  // After a card error nobody knows whether the note is still needed.
  if (note == Note::Unreadable || setAside == Found::Unknown || inPlace == Found::Unknown) {
    LOG_ERR("FRP", "Card error: %s stays for the next try", kNotePath);
    return;
  }
  // A file under `path` is the new one, whose rename was the last step, or one that came since.
  if (setAside == Found::Yes && inPlace == Found::No) {
    if (!Storage.rename(aside.c_str(), path.c_str())) {
      LOG_ERR("FRP", "Could not give %s its name %s back", aside.c_str(), path.c_str());
      return;
    }
    LOG_INF("FRP", "%s has its name back, from a rename that was cut short", path.c_str());
    if (!incoming.empty() && Storage.exists(incoming.c_str()) && !Storage.remove(incoming.c_str())) {
      LOG_ERR("FRP", "Could not remove %s", incoming.c_str());
    }
  }
  dropNote();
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
