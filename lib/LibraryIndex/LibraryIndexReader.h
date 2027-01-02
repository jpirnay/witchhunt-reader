#pragma once

#include <HalStorage.h>

#include <cstdint>
#include <string>

#include "LibraryFormat.h"

// Reads a published book index. Holds one open file and its header; every record, name and path is
// read when asked for, so it costs the same whatever the card holds.
class LibraryIndexReader {
 public:
  LibraryIndexReader() = default;
  ~LibraryIndexReader() { close(); }
  LibraryIndexReader(const LibraryIndexReader&) = delete;
  LibraryIndexReader& operator=(const LibraryIndexReader&) = delete;

  // False, with nothing open, when the file is missing, from another version, or its sections do not
  // fit it. The caller treats all of those as "no index".
  bool open(const std::string& path);
  void close();
  bool isOpen() const { return opened; }

  const library::Header& header() const { return hdr; }
  bool partial() const { return (hdr.flags & library::FLAG_PARTIAL) != 0; }
  // Every book it holds has been looked up, or tried.
  bool finished() const { return (hdr.flags & library::FLAG_UNFINISHED) == 0; }

  bool book(uint16_t index, library::BookRecord& out);
  // The record index of the rank-th newest book, 0 being the newest.
  bool newBook(uint16_t rank, uint16_t& recordIndex);
  bool author(uint16_t index, library::AuthorRecord& out);
  // `count` authors from `first` in one read, which leaves the read window alone.
  bool authors(uint16_t first, uint16_t count, library::AuthorRecord* out);
  // The record index at one slot of the author-books table.
  bool authorBook(uint32_t slot, uint16_t& recordIndex);
  bool blobString(uint32_t offset, std::string& out);
  // An author's name as the books spell it, and its filing name ("Pratchett, Terry") when `filing` is
  // given.
  bool authorName(const library::AuthorRecord& author, std::string& name, std::string* filing = nullptr);

  // Whether the index has search texts of the kind this firmware makes (library::searchText).
  bool hasSearchTexts() const { return opened && hdr.searchText == library::SEARCH_TEXT_REVISION; }
  // Where the first book's search text is in the file.
  uint32_t searchTextsOff() const { return hdr.blobOff + hdr.blobLen; }
  // The search text at `offset`, and `offset` moved to the next book's. `text` is empty for a book not looked up yet
  // (library::TEXT_PENDING_LENGTH).
  bool searchText(uint32_t& offset, library::SearchTextEntry& entry, std::string& text);

  // Reads go through `buffer` (not owned; null for none) until the window is set again: one inside
  // what it last read costs no card call, one outside reads a buffer's worth from there. For a pass
  // that reads the index in order (a build's join), not for the screen's scattered reads.
  void setReadWindow(uint8_t* buffer, size_t size);

 private:
  bool readAt(uint32_t offset, void* out, size_t len);
  bool readDirect(uint32_t offset, void* out, size_t len);

  HalFile file;
  library::Header hdr{};
  uint32_t fileSize = 0;
  uint8_t* window = nullptr;
  size_t windowCap = 0;
  uint32_t windowStart = 0;
  size_t windowFill = 0;
  bool attempted = false;  // an open was tried on `file`, so close() is legal on it
  bool opened = false;
};
