#pragma once

#include <cctype>
#include <string>

namespace txt_chapters {

inline bool heading(const std::string& line, std::string& title) {
  size_t first = 0;
  size_t last = line.size();
  while (first < last && std::isspace(static_cast<unsigned char>(line[first]))) ++first;
  while (last > first && std::isspace(static_cast<unsigned char>(line[last - 1]))) --last;
  if (first == last || last - first > 120) return false;
  title = line.substr(first, last - first);

  if (title.rfind("Chapter ", 0) == 0 || title.rfind("CHAPTER ", 0) == 0) {
    const size_t digit = title.find_first_of("0123456789", 8);
    return digit != std::string::npos;
  }

  const bool numberedChapter = title.rfind("\xE7\xAC\xAC", 0) == 0 &&
      (title.find("\xE7\xAB\xA0") != std::string::npos || title.find("\xE5\x9B\x9E") != std::string::npos);
  const bool unnumberedChapter = title.rfind("\xE5\x8D\xB7", 0) == 0 ||
      title.rfind("\xE6\xA5\x94\xE5\xAD\x90", 0) == 0 || title.rfind("\xE5\xBA\x8F\xE7\xAB\xA0", 0) == 0;
  if (numberedChapter || unnumberedChapter) return true;

  return (title.size() >= 3 && title[0] >= '1' && title[0] <= '9' && title.find('.') != std::string::npos) ||
         (title.size() >= 4 && static_cast<unsigned char>(title[0]) >= 0xE4 &&
          title.find("\xE3\x80\x81") != std::string::npos);
}

}  // namespace txt_chapters
