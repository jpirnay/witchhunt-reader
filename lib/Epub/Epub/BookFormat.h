#pragma once

#include <cstdint>

// What kind of file is behind an Epub (Epub::formatOf()).
enum class BookFormat : uint8_t {
  Epub,  // a ZIP archive
  Txt,   // a plain text file (TextBook, TextFormat)
};
