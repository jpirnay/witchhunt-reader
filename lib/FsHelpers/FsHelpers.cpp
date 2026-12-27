#include "FsHelpers.h"

#include <cctype>
#include <cstdint>
#include <cstring>

#include "NaturalSort.h"

namespace FsHelpers {

namespace {
bool isHexDigit(const char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }

uint8_t hexValue(const char c) {
  if (c >= '0' && c <= '9') return static_cast<uint8_t>(c - '0');
  if (c >= 'a' && c <= 'f') return static_cast<uint8_t>(10 + (c - 'a'));
  return static_cast<uint8_t>(10 + (c - 'A'));
}

// The byte the escape at `i` stands for, -1 where none is.
int escapedByte(const std::string_view text, const size_t i) {
  if (text[i] != '%' || i + 2 >= text.size() || !isHexDigit(text[i + 1]) || !isHexDigit(text[i + 2])) return -1;
  return (hexValue(text[i + 1]) << 4) | hexValue(text[i + 2]);
}

void appendDecoded(const std::string_view text, std::string& out) {
  out.reserve(out.size() + text.size());
  for (size_t i = 0; i < text.size(); i++) {
    if (const int value = escapedByte(text, i); value >= 0) {
      out += static_cast<char>(value);
      i += 2;
      continue;
    }

    out += text[i];
  }
}
}  // namespace

void decodeUriEscapes(const std::string_view path, std::string& decoded) {
  decoded.clear();
  appendDecoded(path, decoded);
}

std::string decodeUriEscapes(const std::string& path) {
  std::string decoded;
  decodeUriEscapes(std::string_view(path), decoded);
  return decoded;
}

bool fitHref(const std::string_view href, char* out, const size_t capacity) {
  if (capacity == 0) return false;
  const bool asWritten = href.size() < capacity;
  size_t length = 0;
  for (size_t i = 0; i < href.size(); ++i) {
    if (length + 1 >= capacity) {
      out[0] = '\0';
      return false;
    }
    const int value = asWritten ? -1 : escapedByte(href, i);
    // Decoded, these would end the path, or make an escape with what stands beside them.
    if (value > 0 && value != '%' && value != '#' && value != '?' && !isHexDigit(static_cast<char>(value))) {
      out[length++] = static_cast<char>(value);
      i += 2;
    } else {
      out[length++] = href[i];
    }
  }
  out[length] = '\0';
  return true;
}

std::string placeName(std::string name) {
  std::string decoded;
  while (name.find('%') != std::string::npos) {
    decodeUriEscapes(std::string_view(name), decoded);
    if (decoded.size() == name.size()) break;
    name.swap(decoded);
  }
  return name;
}

// Process a finalised component in-place, appending it to `out` (preceded by
// '/' if `out` is non-empty) or popping the last component for "..". Used by
// both normalisePath overloads so the parsing rules stay in one place.
static void appendOrPopComponent(std::string& out, const char* compData, size_t compLen) {
  if (compLen == 0) return;
  if (compLen == 1 && compData[0] == '.') return;
  if (compLen == 2 && compData[0] == '.' && compData[1] == '.') {
    if (out.empty()) return;
    const auto lastSlash = out.find_last_of('/');
    if (lastSlash == std::string::npos) {
      out.clear();
    } else {
      out.resize(lastSlash);
    }
    return;
  }
  if (!out.empty()) {
    out.push_back('/');
  }
  out.append(compData, compLen);
}

void normalisePath(const std::string& path, std::string& out) {
  out.clear();
  size_t componentStart = 0;
  for (size_t i = 0; i < path.size(); i++) {
    if (path[i] == '/') {
      appendOrPopComponent(out, path.data() + componentStart, i - componentStart);
      componentStart = i + 1;
    }
  }
  appendOrPopComponent(out, path.data() + componentStart, path.size() - componentStart);
}

std::string normalisePath(const std::string& path) {
  std::string result;
  normalisePath(path, result);
  return result;
}

std::string bookPathOf(const std::string_view folder, const std::string_view href) {
  std::string joined(folder);
  appendDecoded(href, joined);
  return normalisePath(joined);
}

void bookPlaceOf(const std::string_view folder, const std::string_view href, std::string& path, std::string& place,
                 std::string& scratch) {
  const size_t hash = href.find('#');
  scratch.assign(folder);
  appendDecoded(href.substr(0, hash), scratch);
  normalisePath(scratch, path);
  place.clear();
  if (hash != std::string_view::npos) appendDecoded(href.substr(hash + 1), place);
}

bool checkFileExtension(std::string_view fileName, const char* extension) {
  const size_t extLen = strlen(extension);
  if (fileName.length() < extLen) {
    return false;
  }

  const size_t offset = fileName.length() - extLen;
  for (size_t i = 0; i < extLen; i++) {
    if (tolower(static_cast<unsigned char>(fileName[offset + i])) !=
        tolower(static_cast<unsigned char>(extension[i]))) {
      return false;
    }
  }
  return true;
}

bool hasJpgExtension(std::string_view fileName) {
  return checkFileExtension(fileName, ".jpg") || checkFileExtension(fileName, ".jpeg");
}

bool hasPngExtension(std::string_view fileName) { return checkFileExtension(fileName, ".png"); }

bool hasBmpExtension(std::string_view fileName) { return checkFileExtension(fileName, ".bmp"); }

bool hasGifExtension(std::string_view fileName) { return checkFileExtension(fileName, ".gif"); }

bool hasEpubExtension(std::string_view fileName) { return checkFileExtension(fileName, ".epub"); }

bool hasXtcExtension(std::string_view fileName) {
  return checkFileExtension(fileName, ".xtc") || checkFileExtension(fileName, ".xtch");
}

bool hasTxtExtension(std::string_view fileName) { return checkFileExtension(fileName, ".txt"); }

bool hasMarkdownExtension(std::string_view fileName) { return checkFileExtension(fileName, ".md"); }

bool hasTextBookExtension(std::string_view fileName) {
  return hasTxtExtension(fileName) || hasMarkdownExtension(fileName);
}

bool hasCssExtension(std::string_view fileName) { return checkFileExtension(fileName, ".css"); }

std::string extractFolderPath(const std::string& filePath) {
  const auto lastSlash = filePath.find_last_of('/');
  if (lastSlash == std::string::npos || lastSlash == 0) {
    return "/";
  }
  return filePath.substr(0, lastSlash);
}

std::string pathInFolder(const std::string& folder, const std::string& filePath) {
  std::string path = folder;
  if (path.empty() || path.back() != '/') path += '/';
  const auto lastSlash = filePath.find_last_of('/');
  return path.append(filePath, lastSlash == std::string::npos ? 0 : lastSlash + 1, std::string::npos);
}

void sanitizePathComponentForFat32(const char* input, char* output, size_t maxLen) {
  if (maxLen == 0) {
    return;
  }

  size_t i = 0;
  for (; i < maxLen - 1 && input[i] != '\0'; i++) {
    const char c = input[i];
    if (c == '\\' || c == '/' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|' ||
        c == ' ' || (c > 0x00 && c <= 0x1f)) {
      output[i] = '-';
    } else {
      output[i] = c;
    }
  }
  output[i] = '\0';
}

}  // namespace FsHelpers
