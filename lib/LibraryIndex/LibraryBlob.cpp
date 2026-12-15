#include "LibraryBlob.h"

#include <new>

#include "LibraryFormat.h"

namespace library {

namespace {

template <typename File>
bool readString(File& file, std::string& out) {
  uint16_t len = 0;
  if (!readExact(file, &len, sizeof(len)) || len > MAX_STRING) return false;
  out.resize(len);
  return readExact(file, len > 0 ? &out[0] : nullptr, len);
}

template <typename File>
bool writeString(File& file, const std::string& s) {
  if (s.size() > MAX_STRING) return false;
  const auto len = static_cast<uint16_t>(s.size());
  return writeExact(file, &len, sizeof(len)) && writeExact(file, s.data(), s.size());
}

template <typename File>
bool appendEntry(File& names, const uint32_t hash, const bool fromFileAs, const std::string& name,
                 const std::string& filing) {
  const uint8_t flags = fromFileAs ? 1 : 0;
  return writeExact(names, &hash, sizeof(hash)) && writeExact(names, &flags, sizeof(flags)) &&
         writeString(names, name) && writeString(names, filing);
}

}  // namespace

bool readExact(HalFile& file, void* out, const size_t len) {
  return len == 0 || file.read(out, len) == static_cast<int>(len);
}

bool readExact(serialization::BufferedFileReader& file, void* out, const size_t len) {
  return len == 0 || file.read(out, len);
}

bool writeExact(HalFile& file, const void* data, const size_t len) { return len == 0 || file.write(data, len) == len; }

bool writeExact(serialization::BufferedFileWriter& file, const void* data, const size_t len) {
  return len == 0 || file.write(data, len);
}

bool readBlobString(HalFile& file, std::string& out) { return readString(file, out); }
bool readBlobString(serialization::BufferedFileReader& file, std::string& out) { return readString(file, out); }
bool writeBlobString(HalFile& file, const std::string& s) { return writeString(file, s); }
bool writeBlobString(serialization::BufferedFileWriter& file, const std::string& s) { return writeString(file, s); }

bool appendNameEntry(HalFile& names, const uint32_t hash, const bool fromFileAs, const std::string& name,
                     const std::string& filing) {
  return appendEntry(names, hash, fromFileAs, name, filing);
}

bool appendNameEntry(serialization::BufferedFileWriter& names, const uint32_t hash, const bool fromFileAs,
                     const std::string& name, const std::string& filing) {
  return appendEntry(names, hash, fromFileAs, name, filing);
}

StreamBuffer::StreamBuffer(BuildArena& arena, const size_t bytes) : arena_(arena) {
  if (arena.valid()) {
    block_ = arena.reserveBlock();
    data_ = static_cast<uint8_t*>(arena.alloc(bytes, alignof(uint32_t)));
    if (data_ == nullptr) arena.release(block_);
  }
  if (data_ == nullptr) {
    owned_.reset(new (std::nothrow) uint8_t[bytes]);
    data_ = owned_.get();
  }
  size_ = data_ != nullptr ? bytes : 0;
}

StreamBuffer::~StreamBuffer() {
  if (block_.valid()) arena_.release(block_);
}

}  // namespace library
