#pragma once

#include <TextSource.h>

#include <cstdint>
#include <memory>

#include "BookFormat.h"

class Print;

// A kind of text file that is read as a book: all that TextBook knows of it.
struct TextFormat {
  BookFormat format;
  // Goes up when the scan or the writer changes what it makes of the same file: every file of the format is then
  // indexed again, and a saved position names a spine that may begin elsewhere. Not for a change after which a book
  // indexed before still reads as well as it did.
  uint32_t version;
  const char* hrefFolder;  // one that txt_source::parseHref() knows
  // A heading can stand inside a spine item. The writer names it then, h and its offset in the file, and the TOC goes
  // by that name. It does not start a page, as a contents entry of an EPUB does: most sections are shorter than one.
  bool headingsShareItems;
  // This and makeWriter() give null when memory is short.
  std::unique_ptr<TextScan> (*makeScan)(TextScanSink& sink);
  // For a range of a file whose scan gave `formatByte` (TextScanResult).
  std::unique_ptr<TextHtmlWriter> (*makeWriter)(const TextSpine& range, uint8_t formatByte, Print& out);

  // Null for a book that is no text file.
  static const TextFormat* of(BookFormat format);
};
