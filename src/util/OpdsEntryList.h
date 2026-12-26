#pragma once

#include <HalStorage.h>
#include <OpdsEntry.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>

#include "OpdsScratch.h"

// The entries of the catalog page on screen, on the card (OpdsScratch::kPage). How many there are is the server's to
// say (one that does not split its lists sends them all on one page), so neither the entries nor where each starts are
// held in memory.
//
// Written once, on the loop task, while the page arrives: begin(), add() for each entry, finish(). Empty until then,
// whatever the render task asks of it meanwhile. Read afterwards row by row.
class OpdsEntryList {
 public:
  OpdsEntryList() = default;
  OpdsEntryList(const OpdsEntryList&) = delete;
  OpdsEntryList& operator=(const OpdsEntryList&) = delete;

  // Forgets the entries and takes new ones. False when the card has no file for them.
  bool begin();
  void add(const OpdsEntry& entry);
  // The card did not take something of the page being written, so finish() will say no: no use in sending more of it.
  bool failed() const { return failed_; }
  // In front of all others: the link to the previous page, which a feed may name last. One at most.
  void addInFront(const OpdsEntry& entry);
  // The page is complete; `searchTemplate` is kept in the file with it. False, and an empty list, when the card did not
  // take all of it.
  bool finish(const std::string& searchTemplate);
  // Forgets the entries and removes the file.
  void clear();

  size_t size() const { return count_.load(); }
  bool empty() const { return size() == 0; }
  // Whether every entry leads to another page: such a page is all there without a connection.
  bool onlyNavigation() const { return onlyNavigation_; }
  bool offersSearch() const { return offersSearch_; }

  // The finished page as a file of its own, and back.
  bool saveTo(const std::string& path) const;
  bool loadFrom(const std::string& path, std::string& searchTemplate);

  // For several rows in a row: one open file for all of them.
  class Reader {
   public:
    explicit Reader(const OpdsEntryList& list);
    // An entry without a title when there is no such row, or the card does not give it.
    OpdsEntry at(size_t row);

   private:
    HalFile file_;
    uint32_t count_;
    uint32_t indexAt_;
  };

  OpdsEntry at(const size_t row) const { return Reader(*this).at(row); }

 private:
  // Where the entries start, on their way to the index file: written in blocks, or the card would go back and forth
  // between two files for every entry.
  static constexpr size_t kOffsetsHeld = 32;

  void put(const void* bytes, size_t length);
  void putString(const std::string& text);
  uint32_t putEntry(const OpdsEntry& entry);
  void flushOffsets();
  bool takeIndexIn();
  void stopWriting();

  std::atomic<uint32_t> count_{0};
  std::atomic<uint32_t> indexAt_{0};
  bool onlyNavigation_ = true;
  bool offersSearch_ = false;

  // While the page arrives.
  HalFile entries_;
  HalFile index_;
  uint32_t offsets_[kOffsetsHeld] = {};
  size_t offsetsHeld_ = 0;
  uint32_t written_ = 0;  // bytes in entries_
  uint32_t added_ = 0;    // entries, without the one in front
  uint32_t frontAt_ = 0;  // where the one in front starts
  bool hasFront_ = false;
  bool writing_ = false;  // both files are open
  bool failed_ = false;   // the card did not take something
};

// A catalog's root page, kept between visits so the browser opens on it at once, without Wi-Fi.
namespace OpdsRootPage {

// Keeps the finished `list` as the root page of the catalog at `serverUrl`. Only one that leads on or searches: a book
// needs the connection anyway, and until 2.60 a root with books was kept without them, so they were missing at every
// later visit. An empty page leaves the kept one alone.
void keep(const std::string& serverUrl, const OpdsEntryList& list);

// The kept root page into `list`, with its search template. False, and an empty list, when there is none.
bool open(const std::string& serverUrl, OpdsEntryList& list, std::string& searchTemplate);

}  // namespace OpdsRootPage
