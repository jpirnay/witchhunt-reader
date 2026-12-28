#pragma once

// In-memory FAT card for WebDAVHandlerTest. Shadows test/shims/HalStorage.h, which has no folders and no files.
//
// It opens names the way SdFat 2.3.1 does where the handler's protection depends on it: without regard to case,
// after dropping leading spaces and trailing dots and spaces, and through an entry's 8.3 alias (alias()).
//
// What a handle knows of its name depends on how it was opened, exactly as in SdFat:
//  - Opened by its long name, or from openNextFile() on its folder, getName() gives the long name. FatFile::openNext
//    keeps the order of the long-name entries before the short one (FatFile.cpp:671-677).
//  - Opened by its 8.3 alias, getName() gives the alias. FatFile::open compares the requested name with each long
//    name first; for "CROSSP~1" that fails and lfnOrd goes back to 0 (FatFileLFN.cpp:340-341). The short-entry compare
//    then matches (:352) and the entry opens with lfnOrd 0 (:447, FatFile.cpp:557), so isLFN() is false and getName()
//    falls back to getSFN() (FatName.cpp, getName8). The alias prints in capitals: a generated one has no case bits.
// dirIndex() is the index of the entry's short entry in its folder, the same for both handles. A model that gave the
// long name to an alias-opened handle hid a real hole in the path guard (it read "CROSSP~1" back and let it pass).
//
// A file's reads can be made to fail from an offset on (failReadsFrom()), as a card read error does, and its writes
// (failWritesFrom()), as a full card does; an open, a close, a folder walk or a removal can be made to fail
// (failOpen(), failClose(), failListing(), failRemove()).

#include <WString.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

class HalFile {
 public:
  HalFile() = default;
  HalFile(HalFile&& other) noexcept { *this = std::move(other); }
  HalFile& operator=(HalFile&& other) noexcept {
    key_ = std::move(other.key_);
    sfn_ = std::move(other.sfn_);
    open_ = other.open_;
    position_ = other.position_;
    nextMade_ = other.nextMade_;
    other.open_ = false;
    return *this;
  }
  HalFile(const HalFile&) = delete;
  HalFile& operator=(const HalFile&) = delete;

  operator bool() const { return open_; }
  bool isDirectory() const;
  size_t size() const;
  size_t fileSize() const { return size(); }
  bool getModifyDateTime(uint16_t*, uint16_t*) const { return false; }
  void rewindDirectory() { nextMade_ = 0; }
  int available() const;
  // A folder's is where its walk goes on, as SdFat's.
  uint32_t position() const;
  bool seekSet(uint32_t position);
  bool seek(const uint32_t position) { return seekSet(position); }
  // From where it is; as SdFat's, not past the end of a file.
  bool seekCur(int64_t offset) {
    const int64_t to = static_cast<int64_t>(position()) + offset;
    return to >= 0 && to <= static_cast<int64_t>(size()) && seekSet(static_cast<uint32_t>(to));
  }
  int read(void* buffer, size_t bytes);
  size_t write(const uint8_t* buffer, size_t bytes);
  size_t getName(char* name, size_t len) const;
  uint32_t dirIndex() const;
  HalFile openNextFile();
  bool listingCut() const { return cut_; }
  // Device parity: the HAL asserts on closing a handle nothing opened.
  bool close() {
    if (key_.empty()) {
      std::fprintf(stderr, "HalFile::close() on a handle that was never opened: this aborts on device\n");
      std::abort();
    }
    const bool wasOpen = open_;
    open_ = false;
    return !wasOpen || closes();
  }

 private:
  friend class HalStorage;
  bool closes() const;
  std::string key_;  // the entry, by HalStorage::key; empty when nothing was opened
  std::string sfn_;  // the alias it was opened by; empty when opened by its long name or from a folder walk
  bool open_ = false;
  size_t position_ = 0;
  uint64_t nextMade_ = 0;  // a folder's walk goes on from here
  bool cut_ = false;       // the walk ended before the folder did
};

using FsFile = HalFile;

class HalStorage {
 public:
  struct Entry {
    std::string name;  // the long name, as made
    std::string content;
    bool folder = false;
    long failReadsFrom = -1;  // reads at or past this offset fail; -1: none do
    uint64_t made = 0;        // creation order, which a folder lists in
  };

  // A name as SdFat opens it, lower-cased: how names are compared here.
  static std::string fold(const std::string& name) {
    size_t first = 0;
    while (first < name.size() && name[first] == ' ') first++;
    size_t last = name.size();
    while (last > first && (name[last - 1] == '.' || name[last - 1] == ' ')) last--;
    std::string folded = name.substr(first, last - first);
    for (char& c : folded) {
      if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return folded;
  }
  static std::string join(const std::string& parent, const std::string& name) {
    return parent == "/" ? "/" + name : parent + "/" + name;
  }
  static std::vector<std::string> segments(const std::string& path) {
    std::vector<std::string> out;
    size_t pos = 0;
    while (pos <= path.size()) {
      size_t end = path.find('/', pos);
      if (end == std::string::npos) end = path.size();
      const std::string name = fold(path.substr(pos, end - pos));
      if (!name.empty()) out.push_back(name);
      pos = end + 1;
    }
    return out;
  }

  void reset() {
    otherNames.clear();
    failedFolders.clear();
    entries.clear();
    aliases.clear();
    clearFailures();
    made_ = 0;
  }
  // Makes the folders on the way as needed.
  void putFolder(const std::string& path) { make(path, true, ""); }
  void put(const std::string& path, const std::string& content) { make(path, false, content); }
  // `aliasPath` (a parent's real path plus the alias) opens the entry at `realPath`.
  void alias(const std::string& aliasPath, const std::string& realPath) {
    const auto real = find(realPath);
    if (!real) std::abort();
    std::string sfn = lastName(aliasPath);
    for (char& c : sfn) {
      if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    }
    aliases[key(aliasPath)] = Alias{*real, sfn};
  }
  void failOpen(const std::string& path) { failedOpens.insert(key(path)); }
  void failRemove(const std::string& path) { failedRemoves.insert(key(path)); }
  // The card gives an error where it is asked for `path`: neither there nor not there (exists() says no), and it does
  // not open.
  void failLookUp(const std::string& path) {
    failedLookUps.insert(key(path));
    failOpen(path);
  }
  // The file at `path`, now or once there is one, takes no byte at `offset` or after it.
  void failWritesFrom(const std::string& path, const size_t offset) { failedWrites[key(path)] = offset; }
  // The card gives an error when the file at `path` is closed, now or once there is one.
  void failClose(const std::string& path) { failedCloses.insert(key(path)); }
  // The entry at `path` cannot be renamed, now or once there is one.
  void failRename(const std::string& path) { failedRenames.insert(key(path)); }
  // Everything the card refused works from here on.
  void clearFailures() {
    failedOpens.clear();
    failedListings.clear();
    failedLookUps.clear();
    failedRemoves.clear();
    failedRenames.clear();
    failedWrites.clear();
    failedCloses.clear();
  }
  // The folder's walk finds nothing more from its entry `from` on (0: the first).
  void failListing(const std::string& path, const size_t from = 0) { failedListings[key(path)] = from; }
  void failReadsFrom(const std::string& path, const long offset) { entry(path).failReadsFrom = offset; }
  // The folder has another name since a cut rename: rmdir() takes this one with files in it, which stay by the other.
  void haveOtherName(const std::string& path) { otherNames.insert(key(path)); }
  // The card gives an error when the folder is removed.
  void failFolder(const std::string& path) { failedFolders.insert(key(path)); }
  // Content of the file at `path`; "<none>" when there is none.
  std::string content(const std::string& path) const {
    const auto found = find(path);
    return found ? entries.at(*found).content : "<none>";
  }

  // The key of the entry `path` opens, if any: each name matched as SdFat matches it, long name or alias. `sfn`, when
  // given, is set to the alias the last name matched through, and left empty when it matched a long name.
  std::optional<std::string> find(const std::string& path, std::string* sfn = nullptr) const {
    std::string at = "/";
    if (sfn) sfn->clear();
    for (const std::string& name : segments(path)) {
      const std::string next = join(at, name);
      if (sfn) sfn->clear();
      if (entries.count(next) != 0) {
        at = next;
        continue;
      }
      const auto alias = aliases.find(next);
      if (alias == aliases.end()) return std::nullopt;
      at = alias->second.key;
      if (sfn) *sfn = alias->second.sfn;
    }
    return at;
  }

  bool exists(const char* path) { return failedLookUps.count(key(path)) == 0 && find(path).has_value(); }
  enum class Found : uint8_t { Yes, No, Unknown };
  Found lookUp(const char* path) {
    if (failedLookUps.count(key(path)) != 0) return Found::Unknown;
    return exists(path) ? Found::Yes : Found::No;
  }
  HalFile open(const char* path, int = 0) {
    HalFile file;
    file.key_ = "?";  // tried, like the HAL's handle on a failed open: close() is legal on it
    std::string sfn;
    const auto found = find(path, &sfn);
    if (found && failedOpens.count(key(path)) == 0) {
      file.key_ = *found;
      file.open_ = true;
      file.sfn_ = sfn;
    }
    return file;
  }
  HalFile openRaw(const char* path) { return open(path); }
  bool ensureDirectoryExists(const char* path) {
    if (!exists(path)) putFolder(path);
    return true;
  }
  bool openFileForRead(const char*, const char* path, HalFile& file) {
    file = open(path);
    return file && !file.isDirectory();
  }
  bool openFileForRead(const char* module, const std::string& path, HalFile& file) {
    return openFileForRead(module, path.c_str(), file);
  }
  bool openFileForWrite(const char*, const char* path, HalFile& file) {
    file = HalFile();
    file.key_ = "?";
    const auto parent = find(parentOf(path));
    const std::vector<std::string> names = segments(path);
    if (!parent || names.empty() || !isFolderKey(*parent)) return false;
    const std::string k = join(*parent, names.back());
    if (entries.count(k) != 0 && entries[k].folder) return false;
    Entry& e = entries[k];
    e = Entry{lastName(path), "", false, -1, made_++};
    file.key_ = k;
    file.open_ = true;
    return true;
  }
  bool openFileForWrite(const char* module, const std::string& path, HalFile& file) {
    return openFileForWrite(module, path.c_str(), file);
  }
  bool openFileForWrite(const char* module, const String& path, HalFile& file) {
    return openFileForWrite(module, path.c_str(), file);
  }
  bool mkdir(const char* path, bool = true) {
    if (exists(path)) return false;
    make(path, true, "");
    return true;
  }
  // A rename onto a name that is taken fails, as SdFat's does.
  bool rename(const char* from, const char* to) {
    const auto source = find(from);
    const auto parent = find(parentOf(to));
    const std::vector<std::string> names = segments(to);
    if (!source || !parent || names.empty() || exists(to) || failedRenames.count(*source) != 0) return false;
    const std::string target = join(*parent, names.back());
    std::map<std::string, Entry> moved;
    const std::string prefix = *source + "/";
    for (auto it = entries.begin(); it != entries.end();) {
      if (it->first == *source || it->first.rfind(prefix, 0) == 0) {
        moved[target + it->first.substr(source->size())] = it->second;
        it = entries.erase(it);
      } else {
        ++it;
      }
    }
    moved[target].name = lastName(to);
    entries.insert(moved.begin(), moved.end());
    return true;
  }
  bool remove(const char* path) {
    const auto found = find(path);
    if (!found || entries[*found].folder || failedRemoves.count(*found) != 0) return false;
    entries.erase(*found);
    return true;
  }
  bool rmdir(const char* path) {
    const auto found = find(path);
    if (!found || !entries[*found].folder || failedFolders.count(*found) != 0) return false;
    if (otherNames.count(*found) != 0) return removeDir(path);
    if (!childrenOf(*found).empty()) return false;
    entries.erase(*found);
    return true;
  }
  enum class FolderRemoval : uint8_t { Removed, NotEmpty, Failed };
  FolderRemoval removeFolder(const char* path) {
    if (rmdir(path)) return FolderRemoval::Removed;
    const auto found = find(path);
    if (!found || !entries[*found].folder || failedFolders.count(*found) != 0) return FolderRemoval::Failed;
    return FolderRemoval::NotEmpty;
  }
  bool removeDir(const char* path) {
    const auto found = find(path);
    if (!found || !entries[*found].folder) return false;
    const std::string prefix = *found + "/";
    for (const std::string& stays : failedRemoves) {
      if (stays.rfind(prefix, 0) == 0) return false;
    }
    for (auto it = entries.begin(); it != entries.end();) {
      it = (it->first == *found || it->first.rfind(prefix, 0) == 0) ? entries.erase(it) : std::next(it);
    }
    return true;
  }
  bool areSameFile(const char* first, const char* second, bool& same) {
    const auto a = find(first);
    const auto b = find(second);
    same = a && b && *a == *b;
    return a && b;
  }

  // The children of the folder at `k`, in the order they were made.
  std::vector<std::string> childrenOf(const std::string& k) const {
    std::vector<std::string> children;
    for (const auto& [childKey, e] : entries) {
      if (childKey != k && parentOf(childKey) == k) children.push_back(childKey);
    }
    std::sort(children.begin(), children.end(),
              [this](const std::string& a, const std::string& b) { return entries.at(a).made < entries.at(b).made; });
    return children;
  }
  bool isFolderKey(const std::string& k) const { return k == "/" || (entries.count(k) != 0 && entries.at(k).folder); }

  static HalStorage& getInstance() {
    static HalStorage instance;
    return instance;
  }

  struct Alias {
    std::string key;  // of the entry it opens
    std::string sfn;  // as SdFat prints it
  };
  std::set<std::string> otherNames;              // keys of folders that rmdir() takes with files in them
  std::set<std::string> failedFolders;           // keys of folders that rmdir() leaves for a card error
  std::map<std::string, Entry> entries;          // by key: the real path, folded
  std::map<std::string, Alias> aliases;          // by folded alias path
  std::set<std::string> failedLookUps;           // folded paths lookUp() cannot tell about
  std::set<std::string> failedOpens;             // folded paths whose open() fails
  std::set<std::string> failedRemoves;           // keys of files that remove() leaves there
  std::set<std::string> failedRenames;           // keys of entries that rename() leaves where they are
  std::map<std::string, size_t> failedWrites;    // keys of files, and the offset from which they take no bytes
  std::set<std::string> failedCloses;            // keys of files whose close() fails
  std::map<std::string, size_t> failedListings;  // keys of folders, and the entry whose openNextFile() finds nothing

 private:
  static std::string key(const std::string& path) {
    std::string k = "/";
    for (const std::string& name : segments(path)) k = join(k, name);
    return k;
  }
  static std::string parentOf(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos || slash == 0 ? "/" : path.substr(0, slash);
  }
  static std::string lastName(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
  }
  Entry& entry(const std::string& path) {
    const auto found = find(path);
    if (!found) std::abort();
    return entries[*found];
  }
  // `path` as a test spells it: "/Folder/name", no empty or trimmed segments.
  void make(const std::string& path, const bool folder, const std::string& content) {
    std::string at = "/";
    size_t pos = 1;
    while (pos <= path.size()) {
      size_t end = path.find('/', pos);
      if (end == std::string::npos) end = path.size();
      const std::string name = path.substr(pos, end - pos);
      pos = end + 1;
      at = join(at, fold(name));
      const bool last = pos > path.size();
      if (entries.count(at) == 0 || last) entries[at] = Entry{name, last ? content : "", !last || folder, -1, made_++};
    }
  }

  uint64_t made_ = 0;
};

#define Storage HalStorage::getInstance()

inline bool HalFile::isDirectory() const { return open_ && Storage.isFolderKey(key_); }
inline size_t HalFile::size() const { return open_ && !isDirectory() ? Storage.entries.at(key_).content.size() : 0; }
inline int HalFile::available() const { return static_cast<int>(size() - std::min(size(), position_)); }
inline uint32_t HalFile::position() const { return static_cast<uint32_t>(isDirectory() ? nextMade_ : position_); }
inline bool HalFile::seekSet(const uint32_t position) {
  if (!open_) return false;
  if (isDirectory()) {
    nextMade_ = position;
  } else {
    position_ = position;
  }
  return true;
}
inline int HalFile::read(void* buffer, const size_t bytes) {
  if (!open_ || isDirectory()) return -1;
  const HalStorage::Entry& e = Storage.entries.at(key_);
  if (e.failReadsFrom >= 0 && position_ >= static_cast<size_t>(e.failReadsFrom)) return -1;
  size_t got = std::min(bytes, e.content.size() - std::min(e.content.size(), position_));
  if (e.failReadsFrom >= 0) got = std::min(got, static_cast<size_t>(e.failReadsFrom) - position_);
  std::memcpy(buffer, e.content.data() + position_, got);
  position_ += got;
  return static_cast<int>(got);
}
inline size_t HalFile::write(const uint8_t* buffer, const size_t bytes) {
  if (!open_ || isDirectory()) return 0;
  std::string& content = Storage.entries.at(key_).content;
  const auto full = Storage.failedWrites.find(key_);
  size_t taken = bytes;
  if (full != Storage.failedWrites.end()) {
    taken = std::min(bytes, full->second - std::min(full->second, content.size()));
  }
  content.append(reinterpret_cast<const char*>(buffer), taken);
  return taken;
}
inline bool HalFile::closes() const { return Storage.failedCloses.count(key_) == 0; }
inline size_t HalFile::getName(char* name, const size_t len) const {
  const std::string real = key_ == "/" ? "/" : !sfn_.empty() ? sfn_ : Storage.entries.at(key_).name;
  if (!open_ || real.size() + 1 > len) {
    if (len > 0) name[0] = '\0';
    return 0;
  }
  std::memcpy(name, real.c_str(), real.size() + 1);
  return real.size();
}
inline uint32_t HalFile::dirIndex() const {
  return open_ && key_ != "/" ? static_cast<uint32_t>(Storage.entries.at(key_).made) : 0;
}
inline HalFile HalFile::openNextFile() {
  HalFile next;
  next.key_ = "?";
  if (!open_ || !isDirectory()) return next;
  const auto failed = Storage.failedListings.find(key_);
  size_t at = 0;
  // By place, not by count: an entry removed during the walk moves none of the others, as on a card.
  for (const std::string& child : Storage.childrenOf(key_)) {
    const uint64_t made = Storage.entries.at(child).made;
    if (failed != Storage.failedListings.end() && at++ >= failed->second) {
      cut_ = true;
      break;
    }
    if (made < nextMade_) continue;
    nextMade_ = made + 1;
    next.key_ = child;
    next.open_ = true;
    break;
  }
  return next;
}
