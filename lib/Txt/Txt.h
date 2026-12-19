#pragma once

#include <HalStorage.h>

#include <memory>
#include <string>

class Txt {
  std::string filepath;
  std::string cacheBasePath;
  std::string cachePath;
  bool gbk = false;
  bool loaded = false;
  size_t fileSize = 0;

 public:
  explicit Txt(std::string path, std::string cacheBasePath);

  bool load();
  bool usesGbk() const { return gbk; }
  [[nodiscard]] const std::string& getPath() const { return filepath; }
  [[nodiscard]] const std::string& getCachePath() const { return cachePath; }
  [[nodiscard]] std::string getTitle() const;
  [[nodiscard]] size_t getFileSize() const { return fileSize; }

  void setupCacheDir() const;

  // Cover image support - looks for cover.bmp/jpg/jpeg/png in same folder as txt file
  [[nodiscard]] std::string getCoverBmpPath() const;
  // True when generateCoverBmp() would return immediately from its cache: the cover is there, whole, and not a 2-bit
  // conversion from an earlier firmware. Needs no load() — the path is derived in the constructor — so a caller can
  // ask "is this going to be slow?" before committing to the work. See Epub::coverBmpReady.
  [[nodiscard]] bool coverBmpReady() const;
  [[nodiscard]] bool generateCoverBmp() const;
  [[nodiscard]] std::string findCoverImage() const;

  // Thumbnail support - generates a surrogate placeholder cover BMP
  [[nodiscard]] std::string getThumbBmpPath() const;
  [[nodiscard]] std::string getThumbBmpPath(int height) const;
  [[nodiscard]] std::string getThumbBmpPath(int width, int height) const;
  [[nodiscard]] bool generateThumbBmp(int height) const;
  [[nodiscard]] bool generateThumbBmp(int width, int height) const;

  // Read content from file
  [[nodiscard]] bool readContent(uint8_t* buffer, size_t offset, size_t length) const;
};
