#pragma once
#include <WString.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace FsHelpers {

// What getName() needs for any name on the card: a long file name is up to 255 UTF-16 units, so up to
// 765 bytes of UTF-8. A smaller buffer gets an empty name back for one that does not fit.
constexpr size_t MAX_FILE_NAME_BYTES = 768;

std::string decodeUriEscapes(const std::string& path);
// Out-parameter overload: decodes into `out`, reusing its capacity (for per-entry loops).
void decodeUriEscapes(std::string_view path, std::string& out);
// Copies the link `href` into `out`, its NUL included: as written where it fits, else with its escapes decoded, which
// takes a Chinese character from nine bytes to three. An escaped '%', '#', '?', NUL or hex digit stays, so that
// decodeUriEscapes() makes the same of the copy as of the link. False: it fits neither way, and `out` is empty.
bool fitHref(std::string_view href, char* out, size_t capacity);
// What the name of a place in a chapter is compared by: an id, and the fragment of a link, a contents entry or a
// printed page. Decoded until nothing changes, as books escape the id's letters in the link, in the id and the link
// alike, or an id that is itself written in escapes once more in the link, as the rules ask. Ids of one chapter that
// differ only in that become one, and the first of them stands for all.
std::string placeName(std::string name);

std::string normalisePath(const std::string& path);
// Out-parameter overload that reuses `out`'s capacity and performs the
// normalisation in-place without allocating a temporary components vector.
// Use inside hot loops to keep heap fragmentation bounded.
void normalisePath(const std::string& path, std::string& out);

// The archive path that the address `href` leads to, written in a document of `folder` ("", or a path ending in '/').
// Every address of a book goes through here or bookPlaceOf(). Only the address is decoded: the folder is a path
// already, and decoded with it one named "50%41" became "50A".
std::string bookPathOf(std::string_view folder, std::string_view href);
// The same for an address that may name a place: what follows its first '#', decoded, is `place`, else that is empty.
// The '#' is looked for in the address as written: the folder, and a file name in escapes, may hold one. `scratch`
// keeps its capacity, for loops over a book's lists.
void bookPlaceOf(std::string_view folder, std::string_view href, std::string& path, std::string& place,
                 std::string& scratch);

/**
 * Check if the given filename ends with the specified extension (case-insensitive).
 */
bool checkFileExtension(std::string_view fileName, const char* extension);
inline bool checkFileExtension(const String& fileName, const char* extension) {
  return checkFileExtension(std::string_view{fileName.c_str(), fileName.length()}, extension);
}

// Check for either .jpg or .jpeg extension (case-insensitive)
bool hasJpgExtension(std::string_view fileName);
inline bool hasJpgExtension(const String& fileName) {
  return hasJpgExtension(std::string_view{fileName.c_str(), fileName.length()});
}

// Check for .png extension (case-insensitive)
bool hasPngExtension(std::string_view fileName);
inline bool hasPngExtension(const String& fileName) {
  return hasPngExtension(std::string_view{fileName.c_str(), fileName.length()});
}

// Check for .bmp extension (case-insensitive)
bool hasBmpExtension(std::string_view fileName);

// Check for .gif extension (case-insensitive)
bool hasGifExtension(std::string_view fileName);
inline bool hasGifExtension(const String& fileName) {
  return hasGifExtension(std::string_view{fileName.c_str(), fileName.length()});
}

// Check for .epub extension (case-insensitive)
bool hasEpubExtension(std::string_view fileName);
inline bool hasEpubExtension(const String& fileName) {
  return hasEpubExtension(std::string_view{fileName.c_str(), fileName.length()});
}

// Check for either .xtc or .xtch extension (case-insensitive)
bool hasXtcExtension(std::string_view fileName);
inline bool hasXtcExtension(const String& fileName) {
  return hasXtcExtension(std::string_view{fileName.c_str(), fileName.length()});
}

// Check for .txt extension (case-insensitive)
bool hasTxtExtension(std::string_view fileName);
inline bool hasTxtExtension(const String& fileName) {
  return hasTxtExtension(std::string_view{fileName.c_str(), fileName.length()});
}

// Check for .md extension (case-insensitive)
bool hasMarkdownExtension(std::string_view fileName);
inline bool hasMarkdownExtension(const String& fileName) {
  return hasMarkdownExtension(std::string_view{fileName.c_str(), fileName.length()});
}

// Whether the file is a text the EPUB reader opens as a book, .txt or .md (Epub::formatOf).
bool hasTextBookExtension(std::string_view fileName);
inline bool hasTextBookExtension(const String& fileName) {
  return hasTextBookExtension(std::string_view{fileName.c_str(), fileName.length()});
}

// Check for .css extension (case-insensitive)
bool hasCssExtension(std::string_view fileName);
inline bool hasCssExtension(const String& fileName) {
  return hasCssExtension(std::string_view{fileName.c_str(), fileName.length()});
}

std::string extractFolderPath(const std::string& filePath);

// Where the file at `filePath` is once it has been moved to `folder`: under its own name, whatever folders it was in.
std::string pathInFolder(const std::string& folder, const std::string& filePath);

/**
 * Sanitize a filename/path component for FAT32 in a caller-provided buffer.
 * Replaces invalid path characters, spaces, and control characters with '-'.
 */
void sanitizePathComponentForFat32(const char* input, char* output, size_t maxLen);

/**
 * Natural case-insensitive string compare: digit runs compare by numeric value
 * (leading zeros ignored), everything else byte-wise after tolower.
 * Returns <0, 0 or >0 like strcmp.
 */
int naturalCompare(const char* s1, const char* s2);

/**
 * Write an order-preserving byte encoding of `name` into `out` (up to `cap`
 * bytes, no terminator); returns the number of bytes written. Bytewise
 * comparison of two full keys matches naturalCompare on the original names;
 * truncated keys are a consistent coarsening (equal prefixes need a
 * naturalCompare fallback). Never emits 0x00, so fixed-size keys can be
 * zero-padded.
 */
size_t naturalSortKey(const char* name, uint8_t* out, size_t cap);

}  // namespace FsHelpers
