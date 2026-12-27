#pragma once
// The card for HyphenationPacksTest: the firmware's paths ("/.crosspoint/hyphenation/...") under a host folder the
// test chooses (HalStorage::root), read through stdio. Only what HyphenationPacks.cpp, FlashFontPartition.cpp and
// FileReplace.cpp call.

#include <cstdint>
#include <cstdio>
#include <string>

class HalFile {
 public:
  HalFile() = default;
  ~HalFile() { closeQuiet(); }
  HalFile(HalFile&& o) noexcept : fp_(o.fp_) { o.fp_ = nullptr; }
  HalFile& operator=(HalFile&& o) noexcept {
    if (this != &o) {
      closeQuiet();
      fp_ = o.fp_;
      o.fp_ = nullptr;
    }
    return *this;
  }
  HalFile(const HalFile&) = delete;
  HalFile& operator=(const HalFile&) = delete;

  bool openForRead(const std::string& path) {
    closeQuiet();
    fp_ = std::fopen(path.c_str(), "rb");
    return fp_ != nullptr;
  }
  bool openForWrite(const std::string& path) {
    closeQuiet();
    fp_ = std::fopen(path.c_str(), "wb");
    return fp_ != nullptr;
  }
  bool isOpen() const { return fp_ != nullptr; }
  bool isDirectory() const { return false; }
  explicit operator bool() const { return isOpen(); }
  size_t fileSize() const {
    if (!fp_) return 0;
    const long at = std::ftell(fp_);
    std::fseek(fp_, 0, SEEK_END);
    const long size = std::ftell(fp_);
    std::fseek(fp_, at, SEEK_SET);
    return size < 0 ? 0 : static_cast<size_t>(size);
  }
  bool seekSet(const uint32_t offset) { return fp_ && std::fseek(fp_, static_cast<long>(offset), SEEK_SET) == 0; }
  int read(void* dst, const size_t len) {
    ++reads;
    return fp_ ? static_cast<int>(std::fread(dst, 1, len, fp_)) : -1;
  }
  size_t write(const uint8_t* src, const size_t len) { return fp_ ? std::fwrite(src, 1, len, fp_) : 0; }
  bool close() {
    closeQuiet();
    return true;
  }

  // Reads from any card file since the test last reset it.
  static inline uint32_t reads = 0;

 private:
  void closeQuiet() {
    if (fp_) std::fclose(fp_);
    fp_ = nullptr;
  }
  std::FILE* fp_ = nullptr;
};

class HalStorage {
 public:
  using oflag_t = int;
  HalFile open(const char* path, oflag_t = 0) {
    HalFile f;
    f.openForRead(root + path);
    return f;
  }
  bool openFileForRead(const char*, const char* path, HalFile& f) { return f.openForRead(root + path); }
  bool openFileForWrite(const char*, const char* path, HalFile& f) { return f.openForWrite(root + path); }
  bool exists(const char* path) {
    HalFile f;
    return f.openForRead(root + path);
  }

  enum class Found : uint8_t { Yes, No, Unknown };
  Found lookUp(const char* path) { return exists(path) ? Found::Yes : Found::No; }
  bool rename(const char* from, const char* to) {
    return !exists(to) && std::rename((root + from).c_str(), (root + to).c_str()) == 0;
  }
  bool remove(const char* path) { return std::remove((root + path).c_str()) == 0; }

  static HalStorage& getInstance() {
    static HalStorage inst;
    return inst;
  }

  // The host folder that stands for the card's root.
  std::string root;
};

#define Storage HalStorage::getInstance()
