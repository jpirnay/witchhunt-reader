#pragma once

#include <HalStorage.h>

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

// The entries of pagelist.bin (PageListSink) for the chapter being laid out: which printed page starts at an id. A book
// that is one file brings its whole list, 20 KB for 1,000 pages, so they stay on the card. In memory is a filter of
// their ids, for the many ids of a chapter that no printed page starts at: only one that passes it is looked for.
class ChapterPageList {
 public:
  // Takes the entries of `href`, and of `carriedHref` if not empty: the heading file laid out with the chapter.
  void open(const std::string& cachePath, const std::string& href, const std::string& carriedHref);

  // The label of the first entry without an id: the printed page that starts where the file does. Empty for none.
  const std::string& startLabel() const { return startLabel_; }

  // The label of the printed page that starts at `id`, spelled as FsHelpers::placeName() gives it; false for none.
  bool find(const std::string& id, std::string& label);

 private:
  // Finds this chapter's entries in the list; false where it is not read to its end.
  bool readAll();
  enum class Found : uint8_t { Yes, No, CardError };
  Found search(const std::string& id, uint32_t from, uint32_t to, std::string& label);
  bool isOurs(const std::string& href) const {
    return href == href_ || (!carriedHref_.empty() && href == carriedHref_);
  }

  FsFile file_;
  std::string href_;
  std::string carriedHref_;
  std::string startLabel_;
  // 64 to 2,048 bytes, by the length of the list: with 1,000 pages in the chapter 4 other ids in 1,000 pass. Null where
  // there is no block for it: every id is looked for.
  std::unique_ptr<uint8_t[]> filter_;
  size_t filterBytes_ = 0;
  // Where the entries with an id start and end, and where the one found last ends. The list is in the book's order, so
  // the next is mostly right there.
  uint32_t first_ = 0;
  uint32_t end_ = 0;
  uint32_t next_ = 0;
  // An entry's strings, which keep their room from entry to entry.
  std::string entryHref_;
  std::string entryId_;
};
