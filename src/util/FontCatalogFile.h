#pragma once

#include <HalStorage.h>

#include <cstddef>
#include <cstdint>
#include <memory>

#include "FontCatalog.h"

// The font manifest's families on the card: the Font Manager's list, and what a web "Download all" installs. Written a
// family at a time as FontManifestReader::forEachFamily() hands them over, and read back the same way, or as the rows
// on screen, so that neither is held for the length of the manifest.
//
// Records of one size, record i at i * stride, each a Row and then the family's FontCatalog block. The stride is the
// largest family's, which the reader knows before it hands over the first, so there is no index to hold or to write
// afterwards. Only the instance that wrote the file reads it; one left by a restart is written over by the next.
//
// One task writes and changes it (the loop task). Rows may be read from the render task: every call opens the file.
class FontCatalogFile {
 public:
  using ReadStatus = FontCatalog::ReadStatus;

  // What a list shows of a family. The three flags that change after the build are kept here: read() and find() put
  // them on the family.
  struct Row {
    static constexpr uint8_t kInstalled = 1 << 0;
    static constexpr uint8_t kHasUpdate = 1 << 1;
    static constexpr uint8_t kResumable = 1 << 2;

    uint32_t totalSize = 0;
    uint16_t blockBytes = 0;
    uint8_t state = 0;
    uint8_t reserved = 0;
    char name[32] = {};         // FontInstaller::MAX_FAMILY_NAME_LEN and its terminator
    char description[96] = {};  // cut between characters; the row it is shown on is narrower

    bool installed() const { return (state & kInstalled) != 0; }
    bool hasUpdate() const { return (state & kHasUpdate) != 0; }
    bool hasResumableDownload() const { return (state & kResumable) != 0; }
  };

  // `path` is kept, not copied: a constant.
  explicit FontCatalogFile(const char* path) : path_(path) {}
  ~FontCatalogFile() { remove(); }
  FontCatalogFile(const FontCatalogFile&) = delete;
  FontCatalogFile& operator=(const FontCatalogFile&) = delete;

  // Starts the file anew for families whose blocks take `largestBlock` bytes at most. Nothing can be read before
  // finish(). A failure here or in add() is kept until then.
  void begin(size_t largestBlock);
  void add(const FontCatalog& one);
  // False, the file gone and count() 0, when the card did not take all of it.
  bool finish();
  void remove();

  [[nodiscard]] size_t count() const { return count_; }
  // The family at `index`, alone in `one`. Not Ok: `one` is empty.
  ReadStatus read(size_t index, FontCatalog& one) const;
  // The first family from `index` on that `match` takes, left in `one`, and `index` its place; count() for none. Not
  // Ok: `index` is the family that could not be read.
  using Match = bool (*)(const void* ctx, const FontCatalog& one);
  ReadStatus find(size_t& index, FontCatalog& one, Match match, const void* ctx) const;
  // Writes the installed, update and resumable flags of `one`, which read() or find() gave for `index`.
  bool setState(size_t index, const FontCatalog& one);
  // Reads up to `rows` rows from `first` on, and returns how many.
  size_t readRows(size_t first, Row* out, size_t rows) const;

 private:
  bool open(HalFile& file) const;
  ReadStatus readAt(HalFile& file, size_t index, FontCatalog& one) const;

  const char* path_;
  HalFile out_;  // open between begin() and finish()
  size_t stride_ = 0;
  size_t written_ = 0;
  size_t count_ = 0;
  bool failed_ = false;
};

// The rows of a FontCatalogFile on screen, kept while the list is drawn and scrolled: kHeld of them (2.2 KB), each in
// the slot of its number, so that a step reads the row it brings in and a page its rows, kAhead at a time: no more than
// kHeld has over a screen of 12, or the rows read ahead would push out ones still shown. More rows on one screen than
// kHeld are read again as they are drawn.
class FontCatalogRows {
 public:
  static constexpr size_t kHeld = 16;
  static constexpr size_t kAhead = 4;

  // Null when there is no such row, the card does not give it, or the memory is not to be had. Until the next at().
  const FontCatalogFile::Row* at(const FontCatalogFile& file, size_t index);
  // The file has changed: rows are read again.
  void forget();
  // forget(), and the memory given back: for a download, whose TLS session needs it.
  void release() { slots_.reset(); }

 private:
  struct Slots {
    FontCatalogFile::Row rows[kHeld];
    size_t index[kHeld];
  };
  std::unique_ptr<Slots> slots_;
};
