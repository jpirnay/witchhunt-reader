#pragma once
// What BookRelocation asks of it: where its cache is.
#include <functional>
#include <string>

class Xtc {
 public:
  Xtc(const std::string& path, const std::string& cacheRoot)
      : cachePath_(cacheRoot + "/xtc_" + std::to_string(std::hash<std::string>{}(path))) {}
  const std::string& getCachePath() const { return cachePath_; }

 private:
  std::string cachePath_;
};
