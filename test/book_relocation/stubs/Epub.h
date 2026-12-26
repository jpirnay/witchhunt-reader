#pragma once
// What BookRelocation asks of an Epub: its format and where its cache is.
#include <Epub/BookFormat.h>

#include <functional>
#include <string>

class Epub {
 public:
  Epub(const std::string& path, const std::string& cacheRoot)
      : cachePath_(cacheRoot + "/epub_" + std::to_string(std::hash<std::string>{}(path))) {}
  static BookFormat formatOf(const std::string& path) {
    const auto ends = [&](const std::string& ext) {
      return path.size() >= ext.size() && path.compare(path.size() - ext.size(), ext.size(), ext) == 0;
    };
    return ends(".md") ? BookFormat::Markdown : ends(".txt") ? BookFormat::Txt : BookFormat::Epub;
  }
  const std::string& getCachePath() const { return cachePath_; }

 private:
  std::string cachePath_;
};
