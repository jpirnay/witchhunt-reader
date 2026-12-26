#pragma once
// In-memory HalStorage for JsonFile and the stores that write through it: a map stands in for the
// card's files, and every writeFile() is counted. A write takes the steps SDCardManager::writeFile()
// takes, and cutAfter stops it after any of them, as a reset or a power cut would.

#include <fcntl.h>

#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "WString.h"

namespace json_file_fixture {

struct State {
  std::map<std::string, std::string> files;
  int writes = 0;
  int cutAfter = -1;          // changes to the card a writeFile() may still make; -1: all of them
  int failLookUps = 0;        // lookups that still answer with a card error
  int failReads = 0;          // reads of an open file that still do
  int failRenames = 0;        // renames that still fail
  std::string failLookUpsOf;  // the one name no lookup finds out about
};

inline State state;

}  // namespace json_file_fixture

// A folder being walked, or an entry the walk gave: the names in it as they were when it was opened.
class HalFile {
 public:
  HalFile() = default;
  static HalFile folder(const std::string& path) {
    HalFile dir;
    dir.open_ = true;
    dir.directory_ = true;
    for (const auto& [file, text] : json_file_fixture::state.files) {
      if (file.rfind(path + "/", 0) != 0) continue;
      const std::string name = file.substr(path.size() + 1);
      if (name.find('/') == std::string::npos) dir.names_.push_back(name);
    }
    return dir;
  }
  static HalFile text(const std::string& content) {
    HalFile file;
    file.open_ = true;
    file.content_ = content;
    return file;
  }
  size_t fileSize() const { return content_.size(); }
  uint64_t fileSize64() const { return content_.size(); }
  bool truncate(uint64_t) { return false; }
  bool seekSet(uint64_t) { return false; }
  size_t write(const void*, size_t) { return 0; }
  bool close() { return true; }
  int read(void* out, const size_t count) {
    if (json_file_fixture::state.failReads > 0) {
      --json_file_fixture::state.failReads;
      return -1;
    }
    const size_t given = content_.copy(static_cast<char*>(out), count, at_);
    at_ += given;
    return static_cast<int>(given);
  }
  explicit operator bool() const { return open_; }
  bool isDirectory() const { return directory_; }
  size_t getName(char* name, const size_t len) const { return std::snprintf(name, len, "%s", name_.c_str()); }
  HalFile openNextFile() {
    HalFile entry;
    if (next_ == names_.size()) return entry;
    entry.open_ = true;
    entry.name_ = names_[next_++];
    return entry;
  }

 private:
  bool open_ = false;
  bool directory_ = false;
  std::string name_;
  std::vector<std::string> names_;
  size_t next_ = 0;
  std::string content_;
  size_t at_ = 0;
};

class HalStorage {
 public:
  HalFile open(const char* path) const { return HalFile::folder(path); }
  bool remove(const char* path) { return json_file_fixture::state.files.erase(path) != 0; }
  bool rename(const char* from, const char* to) {
    if (json_file_fixture::state.failRenames > 0) {
      --json_file_fixture::state.failRenames;
      return false;
    }
    if (!exists(from) || exists(to)) return false;
    move(from, to);
    return true;
  }
  bool exists(const char* path) const { return json_file_fixture::state.files.count(path) != 0; }
  enum class Found { Yes, No, Unknown };
  Found lookUp(const char* path) const {
    if (json_file_fixture::state.failLookUps > 0) {
      --json_file_fixture::state.failLookUps;
      return Found::Unknown;
    }
    if (json_file_fixture::state.failLookUpsOf == path) return Found::Unknown;
    return exists(path) ? Found::Yes : Found::No;
  }
  // As HalStorage's: a missing file whose .bak is there gets the .bak back.
  Found lookUpSaved(const char* path) {
    const Found found = lookUp(path);
    if (found != Found::No) return found;
    auto& files = json_file_fixture::state.files;
    const auto backup = files.find(std::string(path) + ".bak");
    if (backup == files.end()) return Found::No;
    files[path] = backup->second;
    files.erase(backup);
    return Found::Yes;
  }
  bool savedFileExists(const char* path) { return lookUpSaved(path) == Found::Yes; }
  // For RecordFile, whose records no test here reads or writes.
  HalFile open(const char*, int) const { return {}; }
  bool openFileForRead(const char* module, const std::string& path, HalFile& file) const {
    return openFileForRead(module, path.c_str(), file);
  }
  bool openFileForRead(const char*, const char* path, HalFile& file) const {
    if (!exists(path)) return false;
    file = HalFile::text(json_file_fixture::state.files[path]);
    return true;
  }
  String readFile(const char* path) const {
    const auto it = json_file_fixture::state.files.find(path);
    return it == json_file_fixture::state.files.end() ? String() : String(it->second.c_str());
  }
  // SDCardManager::writeFile(), with its recoverWrittenFile() and replaceFile(): the new text goes
  // into <path>.tmp, the old file waits as <path>.bak while that moves in, and goes last.
  bool writeFile(const char* path, const String& content) {
    ++json_file_fixture::state.writes;
    auto& files = json_file_fixture::state.files;
    const std::string main = path;
    const std::string backup = main + ".bak";
    const std::string temp = main + ".tmp";
    if (files.count(backup) != 0) {
      if (files.count(main) != 0 && (!step() || files.erase(main) == 0)) return false;
      if (!step()) return false;
      move(backup, main);
    }
    if (!step()) return false;
    files[temp] = std::string(content.c_str(), content.length());
    const bool previous = files.count(main) != 0;
    if (previous) {
      if (!step()) return false;
      move(main, backup);
    }
    if (!step()) return false;
    move(temp, main);
    if (previous) {
      if (!step()) return false;
      files.erase(backup);
    }
    return true;
  }
  bool mkdir(const char*, bool = true) { return true; }

  static HalStorage& getInstance() {
    static HalStorage instance;
    return instance;
  }

 private:
  // Whether the card still takes one more change.
  static bool step() {
    if (json_file_fixture::state.cutAfter == 0) return false;
    if (json_file_fixture::state.cutAfter > 0) --json_file_fixture::state.cutAfter;
    return true;
  }
  static void move(const std::string& from, const std::string& to) {
    auto& files = json_file_fixture::state.files;
    files[to] = files[from];
    files.erase(from);
  }
};

#define Storage HalStorage::getInstance()
