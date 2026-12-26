#pragma once
#include <string>

class KOReaderDocumentId {
 public:
  static std::string calculateFromFilename(const std::string& path) { return path.substr(path.find_last_of('/') + 1); }
};
