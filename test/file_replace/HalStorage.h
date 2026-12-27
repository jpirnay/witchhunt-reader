#pragma once
// In-memory card for FileReplaceTest, BookmarksTest and FontInstallerTest. Shadows test/shims/HalStorage.h, whose
// exists() is always false. Names compare without regard to case, as on FAT, so one file can be named two ways; a
// rename onto a taken name fails, as SdFat's does (it creates the new entry with O_EXCL); and any
// rename or remove can be made to fail.

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

class HalFile {
 public:
  HalFile() = default;
  HalFile(bool open, bool folder, std::string* data = nullptr, long writeBudget = -1)
      : open_(open), folder_(folder), data_(data), writeBudget_(writeBudget) {}
  bool isDirectory() const { return folder_; }
  // A folder's walk.
  HalFile openNextFile() {
    if (next_ >= children_.size()) return HalFile();
    HalFile child(true, children_[next_].second);
    child.name_ = children_[next_++].first;
    return child;
  }
  size_t getName(char* name, const size_t size) const {
    if (name_.empty() || name_.size() >= size) return 0;
    memcpy(name, name_.c_str(), name_.size() + 1);
    return name_.size();
  }
  bool listingCut() const { return false; }
  bool close() {
    open_ = false;
    return true;
  }
  operator bool() const { return open_; }

  int read(void* buffer, const size_t bytes) {
    ++reads;
    if (data_ == nullptr) return -1;
    if (failReadsFrom >= 0 && position_ >= static_cast<size_t>(failReadsFrom)) {
      ++failedReads;
      return -1;
    }
    const size_t got = std::min(bytes, data_->size() - position_);
    memcpy(buffer, data_->data() + position_, got);
    position_ += got;
    return static_cast<int>(got);
  }
  size_t write(const uint8_t* buffer, const size_t bytes) {
    if (data_ == nullptr) return 0;
    size_t put = bytes;
    if (writeBudget_ >= 0) put = std::min(put, static_cast<size_t>(writeBudget_));
    data_->append(reinterpret_cast<const char*>(buffer), put);
    if (writeBudget_ >= 0) writeBudget_ -= static_cast<long>(put);
    return put;
  }
  int available() const { return data_ == nullptr ? 0 : static_cast<int>(data_->size() - position_); }
  size_t fileSize() const { return data_ == nullptr ? 0 : data_->size(); }
  bool seekSet(const size_t position) {
    if (data_ == nullptr || position > data_->size()) return false;
    position_ = position;
    return true;
  }
  bool seekCur(const int64_t offset) { return seekSet(static_cast<size_t>(static_cast<int64_t>(position_) + offset)); }

  // read() calls on every file, for a test that counts how a file is read.
  static inline size_t reads = 0;
  // Every read that starts here in its file or past it fails, as a bad sector does; -1: none.
  static inline long failReadsFrom = -1;
  static inline size_t failedReads = 0;

 private:
  friend class HalStorage;
  bool open_ = false;
  bool folder_ = false;
  std::string name_;                                    // set for one from openNextFile()
  std::vector<std::pair<std::string, bool>> children_;  // of a folder: name, and whether it is one
  size_t next_ = 0;
  std::string* data_ = nullptr;
  size_t position_ = 0;
  long writeBudget_ = -1;  // bytes a write may still put down; -1: as many as it likes
};

using FsFile = HalFile;

class HalStorage {
 public:
  struct Entry {
    std::string name;  // as spelled when it was made
    std::string content;
    bool folder = false;
  };

  static std::string key(const std::string& path) {
    std::string k;
    k.reserve(path.size());
    for (const char c : path) k.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return k;
  }

  void reset() {
    entries.clear();
    failRenameFrom.clear();
    failRenameTo.clear();
    failRemove.clear();
    failOpen.clear();
    failLookup.clear();
    HalFile::failReadsFrom = -1;
    HalFile::failedReads = 0;
    writeBudget = -1;
    freeBytes = 0;
  }
  void put(const std::string& path, const std::string& content) { entries[key(path)] = {path, content, false}; }
  void putFolder(const std::string& path) { entries[key(path)] = {path, "", true}; }
  // Content of the file at `path`, however it is spelled; "<none>" when there is none.
  std::string content(const std::string& path) const {
    const auto it = entries.find(key(path));
    if (it == entries.end()) return "<none>";
    return it->second.content;
  }

  bool exists(const char* path) { return failLookup.count(key(path)) == 0 && entries.count(key(path)) != 0; }
  enum class Found : uint8_t { Yes, No, Unknown };
  Found lookUp(const char* path) {
    return exists(path) ? Found::Yes : failLookup.count(key(path)) != 0 ? Found::Unknown : Found::No;
  }
  HalFile open(const char* path, int = 0) {
    const auto it = entries.find(key(path));
    if (it == entries.end()) return HalFile();
    HalFile file(true, it->second.folder);
    const std::string prefix = key(path) + "/";
    for (auto in = entries.lower_bound(prefix); in != entries.end() && in->first.rfind(prefix, 0) == 0; ++in) {
      if (in->first.find('/', prefix.size()) != std::string::npos) continue;
      file.children_.emplace_back(in->second.name.substr(in->second.name.rfind('/') + 1), in->second.folder);
    }
    return file;
  }
  bool openFileForRead(const char*, const char* path, HalFile& file) {
    const auto it = entries.find(key(path));
    if (it == entries.end() || it->second.folder || failOpen.count(key(path)) != 0) return false;
    file = HalFile(true, false, &it->second.content);
    return true;
  }
  bool openFileForRead(const char* module, const std::string& path, HalFile& file) {
    return openFileForRead(module, path.c_str(), file);
  }
  // Truncates, as the real one does.
  bool openFileForWrite(const char*, const char* path, HalFile& file) {
    Entry& entry = entries[key(path)];
    entry = {path, "", false};
    file = HalFile(true, false, &entry.content, writeBudget);
    return true;
  }
  bool openFileForWrite(const char* module, const std::string& path, HalFile& file) {
    return openFileForWrite(module, path.c_str(), file);
  }
  bool mkdir(const char*) { return true; }
  bool rename(const char* from, const char* to) {
    if (failRenameFrom.count(key(from)) != 0 || failRenameTo.count(to) != 0) return false;
    const auto it = entries.find(key(from));
    if (it == entries.end() || entries.count(key(to)) != 0) return false;
    Entry moved = it->second;
    moved.name = to;
    entries.erase(it);
    entries[key(to)] = moved;
    // What a folder holds goes with it.
    const std::string prefix = key(from) + "/";
    for (auto in = entries.lower_bound(prefix); in != entries.end() && in->first.rfind(prefix, 0) == 0;) {
      Entry inside = in->second;
      inside.name = to + inside.name.substr(prefix.size() - 1);
      in = entries.erase(in);
      entries[key(inside.name)] = inside;
    }
    return true;
  }
  bool areSameFile(const char* first, const char* second, bool& same) {
    same = exists(first) && key(first) == key(second);
    return exists(first) && exists(second);
  }
  // The file at `path` as the card spells it; "" when there is none.
  std::string spelling(const std::string& path) const {
    const auto it = entries.find(key(path));
    return it == entries.end() ? "" : it->second.name;
  }
  bool remove(const char* path) {
    if (failRemove.count(key(path)) != 0) return false;
    const auto it = entries.find(key(path));
    if (it == entries.end() || it->second.folder) return false;
    entries.erase(it);
    return true;
  }
  // The folder and everything in it.
  bool removeDir(const char* path) {
    const std::string folder = key(path);
    const auto it = entries.find(folder);
    if (it == entries.end() || !it->second.folder) return false;
    entries.erase(it);
    const std::string prefix = folder + "/";
    for (auto inside = entries.lower_bound(prefix); inside != entries.end() && inside->first.rfind(prefix, 0) == 0;) {
      inside = entries.erase(inside);
    }
    return true;
  }
  uint64_t sdFreeBytes() const { return freeBytes; }

  static HalStorage& getInstance() {
    static HalStorage instance;
    return instance;
  }

  std::map<std::string, Entry> entries;  // by key()
  std::set<std::string> failRenameFrom;  // key()s whose rename fails
  std::set<std::string> failRenameTo;    // paths, spelled exactly so, that nothing can be renamed to
  std::set<std::string> failRemove;      // key()s whose remove fails
  std::set<std::string> failOpen;        // key()s that are on the card, but cannot be opened to be read
  std::set<std::string> failLookup;      // key()s the card gives an error for when they are looked for
  long writeBudget = -1;                 // what a file opened for write may take; -1: no limit
  uint64_t freeBytes = 0;                // what sdFreeBytes() reports
};

#define Storage HalStorage::getInstance()
