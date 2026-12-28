#pragma once

// The cover steps CoverThumbLoader drives, with the reader's own signatures. CoverThumbLoaderTest.cpp answers for them.

#include <HalStorage.h>
#include <PngToBmpConverter.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>

#include "Epub/CoverThumbSession.h"
#include "Epub/ThumbResult.h"

class BuildArena;

class ReaderActivity {
 public:
  class CoverExtractSession {
   public:
    enum class Status { Running, Done, Error };
    Status continueStep(size_t chunkBytes);
  };
  struct PngThumbFiles {
    void close() {}
  };

  static std::string coverThumbPlaceholder(const std::string& bookPath) { return bookPath; }
  static std::string sidecarCoverPath(const std::string&) { return {}; }
  static bool isCoverThumbComplete(const std::string& path, int width, int height);
  static bool writeCoverPlaceholderBmp(const std::string& path);
  static ThumbResult ensureCoverThumb(const std::string& bookPath, int height, BuildArena* scratch);
  static ThumbResult ensureCoverThumb(const std::string& bookPath, int width, int height, BuildArena* scratch,
                                      bool crop);
  static ThumbResult ensureCoverThumbs(const std::string& bookPath, const std::pair<int, int>* sizes, int count,
                                       BuildArena* scratch, std::unique_ptr<CoverThumbSession>* sliced);
  static std::unique_ptr<PngDecodeSession> beginPngThumbSession(const std::string& bookPath, int height,
                                                                PngThumbFiles& files, BuildArena* scratch);
  static std::unique_ptr<PngDecodeSession> beginPngThumbSession(const std::string& bookPath, int width, int height,
                                                                PngThumbFiles& files, BuildArena* scratch, bool crop);
  static std::unique_ptr<CoverExtractSession> beginCoverExtractSession(const std::string& bookPath,
                                                                       BuildArena* scratch);
};
