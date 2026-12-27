/**
 * Xtc.h
 *
 * Main XTC ebook class for CrossPoint Reader
 * Provides EPUB-like interface for XTC file handling
 */

#pragma once

#include <BookCache.h>

#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "Xtc/XtcPageRowStream.h"
#include "Xtc/XtcParser.h"
#include "Xtc/XtcTypes.h"

/**
 * XTC Ebook Handler
 *
 * Handles XTC file loading, page access, and cover image generation.
 * Interface is designed to be similar to Epub class for easy integration.
 */
class Xtc {
  std::string filepath;
  std::string cachePath;
  std::unique_ptr<xtc::XtcParser> parser;
  bool loaded;

  // LRU of page indices whose transposed cache files (bw_/gray_) are persisted,
  // most-recent at the back. Bounds reader cache growth (a 640-page book would
  // otherwise leave ~60MB of transposes behind).
  mutable std::deque<uint32_t> pageCacheLru;
  static constexpr size_t kPageCacheMax = 4;

  std::string pageBwCachePath(uint32_t pageIndex) const;
  std::string pageGrayCachePath(uint32_t pageIndex) const;
  void touchPageCache(uint32_t pageIndex) const;  // record use + evict overflow
  void clearPageCache() const;                    // drop all persisted page_* planes

 public:
  explicit Xtc(std::string filepath, const std::string& cacheDir) : filepath(std::move(filepath)), loaded(false) {
    // Create cache key based on filepath (same as Epub)
    cachePath = cacheDir + "/xtc_" + std::to_string(std::hash<std::string>{}(this->filepath));
  }
  ~Xtc() = default;

  /**
   * Load XTC file
   * @return true on success
   */
  bool load();

  /**
   * Clear cached data, leaving what `keep` says (BookCache.h)
   * @return true on success
   */
  bool clearCache(BookCache::Keep keep = BookCache::Keep::Nothing) const;

  /**
   * Setup cache directory
   */
  void setupCacheDir() const;

  // Path accessors
  const std::string& getCachePath() const { return cachePath; }
  const std::string& getPath() const { return filepath; }

  // Metadata
  std::string getTitle() const;
  std::string getAuthor() const;
  // The chapter list, read from the file as it is asked for: see XtcParser.
  size_t chapterCount() const;
  bool visitChapters(size_t first, const xtc::XtcParser::ChapterVisitor& visit) const;
  std::optional<uint16_t> chapterStartAfter(uint32_t page) const;
  std::optional<uint16_t> chapterStartBefore(uint32_t page) const;

  // Cover image support (for sleep screen)
  std::string getCoverBmpPath() const;
  // True when generateCoverBmp() would return immediately from its cache. Needs no load() —
  // the path is derived in the constructor — so a caller can ask "is this going to be slow?"
  // before committing to the work. See Epub::coverBmpReady.
  bool coverBmpReady() const;
  bool generateCoverBmp() const;
  // Thumbnail support (for Continue Reading card)
  std::string getThumbBmpPath() const;
  std::string getThumbBmpPath(int height) const;
  std::string getThumbBmpPath(int width, int height) const;
  bool generateThumbBmp(int height) const;
  bool generateThumbBmp(int width, int height) const;

  // Page access
  uint32_t getPageCount() const;
  uint16_t getPageWidth() const;
  uint16_t getPageHeight() const;
  uint8_t getBitDepth() const;  // 1 = XTC (1-bit), 2 = XTCH (2-bit)

  /**
   * Load page bitmap data
   * @param pageIndex Page index (0-based)
   * @param buffer Output buffer
   * @param bufferSize Buffer size
   * @return Number of bytes read
   */
  size_t loadPage(uint32_t pageIndex, uint8_t* buffer, size_t bufferSize) const;

  /**
   * Open a row-major streaming reader for a page. Avoids allocating the whole
   * page (which fails for XTH on the fragmented heap).
   *
   * When persist is true (reader use) the transposed planes are kept on disk and
   * tracked by an LRU so revisiting a page is a pure read. When false (one-shot
   * previews) the planes are deleted when the stream closes. Returns true if the
   * stream is ready.
   */
  bool openPageRowStream(xtc::XtcPageRowStream& stream, uint32_t pageIndex, bool persist = true) const;

  /**
   * Load page with streaming callback
   * @param pageIndex Page index
   * @param callback Callback for each chunk
   * @param chunkSize Chunk size
   * @return Error code
   */
  xtc::XtcError loadPageStreaming(uint32_t pageIndex,
                                  std::function<void(const uint8_t* data, size_t size, size_t offset)> callback,
                                  size_t chunkSize = 1024) const;

  // Progress calculation
  uint8_t calculateProgress(uint32_t currentPage) const;

  // Check if file is loaded
  bool isLoaded() const { return loaded; }

  // Error information
  xtc::XtcError getLastError() const;
};