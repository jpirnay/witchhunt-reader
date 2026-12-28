#pragma once

#include <string>

class UITheme {
 public:
  static std::string getCoverThumbPath(const std::string& book, const int height) {
    return book + "/" + std::to_string(height);
  }
  static std::string getCoverThumbPath(const std::string& book, const int width, const int height) {
    return book + "/" + std::to_string(width) + "x" + std::to_string(height);
  }
};
