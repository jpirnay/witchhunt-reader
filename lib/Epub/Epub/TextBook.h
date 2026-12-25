#pragma once

#include <HalStorage.h>
#include <TextSource.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

#include "BookMetadataCache.h"
#include "TextFormat.h"
#include "TxtRange.h"

// A text file as the book behind an Epub (docs/future_work/txt-pipeline.md). Where a ZIP book has a package document, a
// text is scanned once for its chapters; where a ZIP book has an entry for each spine item, a text has a range of its
// bytes, written as HTML when asked for. How it is scanned and written is its TextFormat's. Nothing here opens a ZIP.
//
// The idea is crosspoint-reader's PR #3704 (Phạm Bình An, Uri Tauber), which makes one spine of the whole file.
class TextBook {
 public:
  TextBook(const TextFormat& format, std::string path, std::string cachePath)
      : format_(format), path_(std::move(path)), cachePath_(std::move(cachePath)) {}

  // The file name without its folder and extension: a TXT names itself no other way.
  static std::string titleOf(const std::string& path);
  // Whether what a scan counted over `bytes` of a file says that it is not UTF-8.
  static bool isNotUtf8(const TextScanResult& counted, uint32_t bytes);
  // Whether `file` holds a document SpineWriter finished: one cut short lacks the end. How long the whole one is, is
  // known only once it is written. Leaves the file at its start.
  static bool isWholeDocument(FsFile& file);

  // Whether the cache was made from the file as it is now. Reads the record index() left, and with it the format byte.
  bool cacheIsCurrent();
  // The scan: writes book.bin through `cache` and the record beside it. `progress` is given 0 to 90. False when the
  // text is not UTF-8 (refused()), or on an error, which is logged.
  bool index(BookMetadataCache& cache, BuildArena* scratch, void (*progress)(void* ctx, uint8_t percent),
             void* progressCtx);
  // After an index() that failed: the text is in another encoding, which would show as boxes.
  [[nodiscard]] bool refused() const { return refused_; }

  // Writes a range as an HTML document, a buffer at a time, so that a sliced build can stop between them.
  class SpineWriter {
   public:
    // False when the file or memory is not to be had; logged.
    bool begin(const TextBook& book, const txt_source::Range& range, Print& out);
    // Reads up to `size` bytes of the text into `buffer` and writes what they make. False on an error; logged.
    bool step(uint8_t* buffer, size_t size, bool* done);
    // step() without the end of the document, for the count alone.
    bool read(uint8_t* buffer, size_t size, bool* done);
    // Bytes of the text read so far.
    [[nodiscard]] uint32_t bytesRead() const { return bytes_ - left_; }
    [[nodiscard]] uint32_t visibleBytes() const { return writer_ ? writer_->visibleBytes() : 0; }

   private:
    FsFile file_;
    std::unique_ptr<TextHtmlWriter> writer_;
    uint32_t bytes_ = 0;
    uint32_t left_ = 0;
  };

  // The document of the spine item `href` names, in one call: of its first `textCap` bytes where that is not 0. `stop`,
  // where given, ends it early without an error, as `out` sets it.
  bool writeItem(const std::string& href, Print& out, const bool* stop, size_t textCap = 0) const;
  // The length of the item's text: that of its HTML is known only once it is written.
  static bool itemSize(const std::string& href, size_t* size);
  // Where the text after the range starts in the document that begins as it does (TextHtmlWriter::visibleBytes).
  bool visibleBytes(const txt_source::Range& range, uint32_t* out) const;
  // 0 when the file cannot be opened.
  [[nodiscard]] uint32_t fileSize() const;

 private:
  enum class Scanned : uint8_t { Ok, NotUtf8, Failed };
  Scanned scan(BookMetadataCache& cache, BookMetadataCache::BookMetadata& metadata, BuildArena* scratch,
               void (*progress)(void* ctx, uint8_t percent), void* progressCtx);
  bool fingerprint(uint64_t* out) const;
  bool writeRecord() const;

  const TextFormat& format_;
  std::string path_;
  std::string cachePath_;
  uint8_t formatByte_ = 0;  // TextScanResult::formatByte, once it is indexed
  bool refused_ = false;
};
