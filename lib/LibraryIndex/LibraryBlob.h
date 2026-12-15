#pragma once

#include <BufferedFileIO.h>
#include <BuildArena.h>
#include <HalStorage.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

// Exact reads and writes on the index's files, and its strings: a uint16_t length, then the bytes.
// Each comes for a file and for a buffered stream over one: a build reads and writes its files a
// record or a string at a time, and a card call each -- with two or three files taking turns in
// SdFat's one sector cache -- cost the join and every publish of 2,000 books 14 to 29 s on an X4 Pro.
namespace library {

bool readExact(HalFile& file, void* out, size_t len);
bool readExact(serialization::BufferedFileReader& file, void* out, size_t len);
bool writeExact(HalFile& file, const void* data, size_t len);
bool writeExact(serialization::BufferedFileWriter& file, const void* data, size_t len);
// False when the string exceeds MAX_STRING or the file came up short.
bool readBlobString(HalFile& file, std::string& out);
bool readBlobString(serialization::BufferedFileReader& file, std::string& out);
bool writeBlobString(HalFile& file, const std::string& s);
bool writeBlobString(serialization::BufferedFileWriter& file, const std::string& s);

// One entry of a build's names file: the author's hash, whether its filing name came from a file-as,
// its name as the book spells it and its filing name. The one place that format is written.
bool appendNameEntry(HalFile& names, uint32_t hash, bool fromFileAs, const std::string& name,
                     const std::string& filing);
bool appendNameEntry(serialization::BufferedFileWriter& names, uint32_t hash, bool fromFileAs, const std::string& name,
                     const std::string& filing);

// The buffer of one buffered stream in a build step: from the arena when it has room, given back when
// this goes; else from the heap; else none, and the stream goes to the card unbuffered. Taken as a
// block, so nothing else may be allocated from the arena while one lives, apart from later buffers,
// which go first.
class StreamBuffer {
 public:
  static constexpr size_t BYTES = 2048;  // four sectors

  explicit StreamBuffer(BuildArena& arena, size_t bytes = BYTES);
  ~StreamBuffer();
  StreamBuffer(const StreamBuffer&) = delete;
  StreamBuffer& operator=(const StreamBuffer&) = delete;

  uint8_t* data() const { return data_; }
  size_t size() const { return size_; }

 private:
  BuildArena& arena_;
  BuildArena::Block block_;
  std::unique_ptr<uint8_t[]> owned_;
  uint8_t* data_ = nullptr;
  size_t size_ = 0;
};

}  // namespace library
