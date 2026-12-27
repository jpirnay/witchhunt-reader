#pragma once

#include <HalStorage.h>
#include <SeriesIndex.h>

#include <cstdint>
#include <optional>
#include <string>

struct BookDetails;

// Looks through a finished book's folder for the one to read next: the book of the same series with the smallest
// number above the finished one's, else the file that comes next by name.
//
// In steps, for a caller that shows a screen and reads keys between them: a book nobody has opened yet costs a parse of
// its metadata, about 0.3 s, and a folder may hold hundreds.
//
// It reads the whole folder. Neither the files' names nor their order on the card say which one is the next volume:
// stopping early, or at the files after the finished one, gives a wrong book rather than none. It holds the open folder
// and two names, however many files there are.
class NextBookSearch {
 public:
  // Where a book's series and its number come from. `recorded` answers from what the Library has written down
  // (BookDetailsLookup::cached), `parse` reads the book itself when that knows nothing (BookDetailsLookup::parse).
  struct Details {
    bool (*recorded)(void* user, const std::string& path, uint32_t size, BookDetails& out) = nullptr;
    bool (*parse)(void* user, const std::string& path, uint32_t size, BookDetails& out) = nullptr;
    void* user = nullptr;
  };

  // `series` and `seriesIndex` are the finished book's, empty when it names none: the names alone decide then.
  NextBookSearch(const std::string& bookPath, std::string series, const std::string& seriesIndex,
                 const Details& details);

  // Looks at a few files, or into one book. False once the folder is through.
  bool step();
  // The path of the next book, empty when there is none, and until step() has returned false.
  std::string found() const;

 private:
  // The folder's next file; false at its end.
  bool nextFile(std::string& name, uint32_t& size, bool& isBook);
  void lookInto(const std::string& name, uint32_t size);
  std::string pathOf(const std::string& name) const;

  std::string folder_;
  std::string bookName_;
  std::string series_;
  std::optional<SeriesIndex> index_;
  Details details_;
  HalFile dir_;
  bool started_ = false;
  bool done_ = false;
  // The best so far, by file name.
  std::string nextVolume_;
  SeriesIndex nextVolumeIndex_;
  std::string nextByName_;
};
