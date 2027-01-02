#pragma once

#include <HalStorage.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

// What a search in the file browser found: as many rows as there are matches, which the folder or the card decides.
// They are written to the card as the search finds them and read back as the list is scrolled; what is held in memory
// is one piece of kHeld rows.
//
// Scratch files: written anew by the next search, read by nothing else, removed by clear(). Loop task or render task,
// under the render lock, as everything the browser lists.

// One number a row. The first kHeld are kept in memory, so a search that finds no more writes nothing.
class FoundRows {
 public:
  static constexpr size_t kHeld = 64;
  static constexpr uint32_t kNone = UINT32_MAX;

  // `path` is kept, not copied: a constant.
  explicit FoundRows(const char* path) : path_(path) {}
  ~FoundRows() { clear(); }
  FoundRows(const FoundRows&) = delete;
  FoundRows& operator=(const FoundRows&) = delete;

  // Forgets the rows and removes the file.
  void clear();
  void add(uint32_t value);
  // After the last add(): the rows can be read.
  void finish();

  [[nodiscard]] size_t size() const { return count_; }
  // The card did not take all: the list ends before what was found.
  [[nodiscard]] bool cut() const { return cut_; }
  // kNone when there is no such row, or the card does not give it.
  uint32_t at(size_t row);
  void set(size_t row, uint32_t value);
  void erase(size_t row);
  // Keeps the first `count` rows; the list then counts as cut.
  void cutTo(size_t count);

 private:
  bool openFile();
  // Adds the piece on hand to the end of the file.
  bool writePiece();
  bool transfer(size_t row, size_t rows, bool write);
  void dropPiece() { pieceAt_ = pieceRows_ = 0; }

  const char* path_;
  HalFile file_;
  bool onCard_ = false;
  bool cut_ = false;
  size_t count_ = 0;
  size_t pieceAt_ = 0;  // the first row of the piece on hand
  size_t pieceRows_ = 0;
  uint32_t piece_[kHeld] = {};
};

// One path a row: the paths one after the other in a file, and where each starts in a FoundRows. A row can have a note
// beside its path: what it is shown as.
class FoundPaths {
 public:
  FoundPaths(const char* path, const char* startsPath) : path_(path), starts_(startsPath) {}
  ~FoundPaths() { clear(); }
  FoundPaths(const FoundPaths&) = delete;
  FoundPaths& operator=(const FoundPaths&) = delete;

  void clear();
  void add(std::string_view path, std::string_view note = {});
  void finish();

  [[nodiscard]] size_t size() const { return starts_.size(); }
  [[nodiscard]] bool cut() const { return failed_ || starts_.cut(); }
  // "" when there is no such row, or the card does not give it.
  std::string at(size_t row);
  // "" for a row without one, too.
  std::string noteAt(size_t row);
  // The row of `path`, or size().
  size_t find(std::string_view path);
  // The row's note stays.
  void replace(size_t row, std::string_view path);
  void erase(const size_t row) { starts_.erase(row); }

 private:
  // Written a sector at a time while the search runs: it reads folders in between, and the card library has one sector
  // of cache for both, so a path at a time cost a read and a write of the card each.
  static constexpr size_t kBlock = 512;

  // Ahead of each row's bytes: its path's, then its note's.
  struct Lengths {
    uint16_t path;
    uint16_t note;
  };

  bool put(const void* bytes, size_t length);
  bool putRow(std::string_view path, std::string_view note);
  bool flushBlock();
  // The file at the first byte of a row's path, and how long that and the note behind it are. False when the card does
  // not give it.
  bool openRow(size_t row, Lengths& lengths);
  // The next `length` bytes of the file as a string; "" when the card does not give them, or there is no room.
  std::string readText(uint16_t length);
  // The next bytes of the file.
  bool are(std::string_view path);

  const char* path_;
  FoundRows starts_;
  HalFile file_;
  std::unique_ptr<uint8_t[]> block_;  // while the search runs
  size_t blockBytes_ = 0;
  uint32_t onCard_ = 0;  // bytes the card has taken
  bool open_ = false;
  bool failed_ = false;
};
