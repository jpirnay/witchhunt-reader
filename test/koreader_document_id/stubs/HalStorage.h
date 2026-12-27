#pragma once
// In-memory HalStorage for KOReaderDocumentId: one book file whose seeks and reads a test can
// fail at chosen offsets, plus a map standing in for the SD card's other files (the hash cache, the learned method).

#include <fcntl.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "Print.h"
#include "WString.h"

namespace kodoc_fixture {

constexpr const char* kBookPath = "/books/book.epub";

struct State {
  std::string bookPath = kBookPath;
  std::vector<uint8_t> book;                 // contents of bookPath
  long failSeekTo = -1;                      // seekSet() to this offset fails
  long faultReadAt = -1;                     // a read starting here returns faultReadResult instead
  int faultReadResult = -1;                  // -1: I/O error; 0..n-1: a short read of that many bytes
  std::map<std::string, std::string> files;  // every other file
  bool cardFails = false;                    // looking for, opening and reading those gives an error
  int openFiles = 0;
};

inline State state;

}  // namespace kodoc_fixture

class HalFile : public Print {
 public:
  HalFile() = default;
  explicit HalFile(const std::string& path) { openOther(path); }
  HalFile(const HalFile&) = delete;
  HalFile& operator=(const HalFile&) = delete;
  ~HalFile() { close(); }

  bool openBook() {
    open_ = true;
    pos_ = 0;
    ++kodoc_fixture::state.openFiles;
    return true;
  }
  bool openOther(const std::string& path) {
    other_ = path;
    return openBook();
  }
  bool close() {
    if (open_) --kodoc_fixture::state.openFiles;
    open_ = false;
    other_.clear();
    return true;
  }
  explicit operator bool() const { return open_; }

  size_t fileSize() const { return open_ ? size() : 0; }
  uint64_t fileSize64() const { return fileSize(); }
  bool truncate(const uint64_t size) {
    if (!open_ || other_.empty()) return false;
    kodoc_fixture::state.files[other_].resize(static_cast<size_t>(size));
    return true;
  }
  bool getModifyDateTime(uint16_t* pdate, uint16_t* ptime) const {
    *pdate = 0x5A21;
    *ptime = 0x7B3C;
    return open_;
  }
  bool seekSet(size_t pos) {
    if (!open_ || pos > size()) return false;
    if (other_.empty() && static_cast<long>(pos) == kodoc_fixture::state.failSeekTo) return false;
    pos_ = pos;
    return true;
  }
  int read(void* buf, size_t n) {
    if (!open_) return -1;
    size_t take = std::min(n, size() - pos_);
    if (!other_.empty()) {
      if (kodoc_fixture::state.cardFails) return -1;
      std::memcpy(buf, kodoc_fixture::state.files[other_].data() + pos_, take);
      pos_ += take;
      return static_cast<int>(take);
    }
    if (static_cast<long>(pos_) == kodoc_fixture::state.faultReadAt) {
      if (kodoc_fixture::state.faultReadResult < 0) return kodoc_fixture::state.faultReadResult;
      take = std::min(take, static_cast<size_t>(kodoc_fixture::state.faultReadResult));
    }
    std::memcpy(buf, book().data() + pos_, take);
    pos_ += take;
    return static_cast<int>(take);
  }

  size_t write(uint8_t) override { return 0; }
  size_t write(const uint8_t* data, const size_t n) override {
    if (!open_ || other_.empty()) return 0;
    std::string& file = kodoc_fixture::state.files[other_];
    file.replace(pos_, n, reinterpret_cast<const char*>(data), n);
    pos_ += n;
    return n;
  }

 private:
  static const std::vector<uint8_t>& book() { return kodoc_fixture::state.book; }
  size_t size() const { return other_.empty() ? book().size() : kodoc_fixture::state.files[other_].size(); }
  std::string other_;  // the name of the file that is not the book
  bool open_ = false;
  size_t pos_ = 0;
};

using FsFile = HalFile;

class HalStorage {
 public:
  enum class Found : uint8_t { No, Yes, Unknown };
  Found lookUp(const char* path) const {
    if (kodoc_fixture::state.cardFails) return Found::Unknown;
    return exists(path) ? Found::Yes : Found::No;
  }
  bool openFileForRead(const char*, const std::string& path, HalFile& file) {
    if (path == kodoc_fixture::state.bookPath) return file.openBook();
    return !kodoc_fixture::state.cardFails && exists(path.c_str()) && file.openOther(path);
  }
  // Only to write: the file is made if it is not there.
  HalFile open(const char* path, int) {
    kodoc_fixture::state.files.try_emplace(path);
    return HalFile(std::string(path));
  }
  bool exists(const char* path) const {
    return !kodoc_fixture::state.cardFails && kodoc_fixture::state.files.count(path) != 0;
  }
  String readFile(const char* path) const {
    const auto it = kodoc_fixture::state.files.find(path);
    return it == kodoc_fixture::state.files.end() ? String() : String(it->second.c_str());
  }
  bool writeFile(const char* path, const String& content) {
    kodoc_fixture::state.files[path] = content.c_str();
    return true;
  }
  bool ensureDirectoryExists(const char*) { return true; }
  // For RecordFile::setAside(), which nothing here calls.
  bool rename(const char*, const char*) { return false; }
  bool remove(const char*) { return false; }

  static HalStorage& getInstance() {
    static HalStorage instance;
    return instance;
  }
};

#define Storage HalStorage::getInstance()
