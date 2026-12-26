#pragma once
// What BookRelocation asks of it: where its cache is.
#include <functional>
#include <string>

class Txt {
 public:
  Txt(const std::string& path, const std::string& cacheRoot)
      : cachePath_(cacheRoot + "/txt_" + std::to_string(std::hash<std::string>{}(path))) {}
  const std::string& getCachePath() const { return cachePath_; }

 private:
  std::string cachePath_;
};
