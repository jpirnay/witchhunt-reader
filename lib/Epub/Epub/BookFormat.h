#pragma once

#include <cstdint>

// What kind of file is behind an Epub (Epub::formatOf()).
enum class BookFormat : uint8_t {
  Epub,      // a ZIP archive
  Txt,       // a plain text file (TextBook, TextFormat)
  Markdown,  // a .md, which is read in the same way
};

// Whether TextBook reads the file: it is a text, and no archive.
constexpr bool isTextFile(const BookFormat format) {
  switch (format) {
    case BookFormat::Txt:
    case BookFormat::Markdown:
      return true;
    case BookFormat::Epub:
      break;
  }
  return false;
}
