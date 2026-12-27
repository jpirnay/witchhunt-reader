#pragma once

#include <HalStorage.h>
#include <HeapFit.h>
#include <Logging.h>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "Bookmark.h"
#include "BookmarkFile.h"

// Stores starred/bookmarked pages for a single book.
// Persisted as a binary file on SD card within the book's cache directory.
//
// Each bookmark has a StarAnchor at the same index (getAnchors()): what finds an EPUB page's text again after a
// relayout (StarAnchoring.h). The two lists change together, through this class only.
class BookmarkStore {
 public:
  using Bookmark = ::Bookmark;

  // Load bookmarks from the cache directory (e.g. .crosspoint/epub_<hash>/). What a damaged file
  // holds before the damage stands. With too little heap, a card that does not give the file, or a
  // file of a newer firmware, the list stays empty and save() is refused: the file may be fine, and is not to be
  // written over from a part of it.
  void load(const std::string& cachePath) {
    using bookmark_file::ReadResult;

    basePath = cachePath;
    bookmarks.clear();
    anchors.clear();
    dirty = false;
    refused = false;
    writable = true;

    bookmark_file::StarReader stars;
    const ReadResult opened = stars.open(getFilePath());
    if (opened != ReadResult::Ok) {
      writable = opened == ReadResult::Damaged;
      return;
    }
    const auto refuse = [this] {
      std::vector<Bookmark>().swap(bookmarks);
      std::vector<StarAnchor>().swap(anchors);
      writable = false;
    };
    const size_t count = stars.count();
    if (!heapHasBlockFor(count * sizeof(Bookmark))) {
      LOG_ERR("BKM", "Not enough memory for %u bookmarks", static_cast<unsigned>(count));
      return refuse();
    }
    bookmarks.reserve(count);
    if (!heapHasBlockFor(count * sizeof(StarAnchor))) {
      LOG_ERR("BKM", "Not enough memory for %u anchors", static_cast<unsigned>(count));
      return refuse();
    }
    anchors.reserve(count);

    for (size_t i = 0; i < count; i++) {
      Bookmark bm;
      StarAnchor anchor;
      const ReadResult result = stars.next(bm, anchor);
      if (result == ReadResult::Damaged) break;
      if (result != ReadResult::Ok) return refuse();
      bookmarks.push_back(std::move(bm));
      anchors.push_back(std::move(anchor));
    }
    const auto setPicture = [this](const size_t star, const uint16_t picture, const uint16_t pictures) {
      anchors[star].picture = picture;
      anchors[star].pictures = pictures;
    };
    if (stars.readPictures(setPicture) == ReadResult::Unreadable) return refuse();

    LOG_DBG("BKM", "Loaded %u bookmarks", static_cast<unsigned>(bookmarks.size()));
  }

  // Save bookmarks to SD card (only if changed).
  void save() {
    if (!dirty || basePath.empty()) {
      return;
    }

    if (!writable) {
      LOG_ERR("BKM", "Not saving over a file that could not be read");
      FailedSaves::note();
      return;
    }

    if (bookmarks.size() > MAX_BOOKMARKS) {
      LOG_ERR("BKM", "Too many bookmarks to save: %u", static_cast<unsigned>(bookmarks.size()));
      refused = true;
      return;
    }

    const bool saved = bookmark_file::replaceFile("BKM", getFilePath(), [this](FsFile& f) {
      const auto count = static_cast<uint16_t>(bookmarks.size());
      bool ok = bookmark_file::writePod(f, bookmark_file::kStarsVersion) && bookmark_file::writePod(f, count);
      for (size_t i = 0; ok && i < bookmarks.size(); i++) {
        ok = bookmark_file::writeBookmark(f, bookmarks[i]) && bookmark_file::writeStarAnchor(f, anchors[i]);
      }
      return ok && bookmark_file::writePicturePages(f, anchors);
    });
    refused = !saved;
    if (!saved) {
      LOG_ERR("BKM", "Failed to save bookmarks");
      return;
    }
    dirty = false;
    LOG_DBG("BKM", "Saved %u bookmarks", static_cast<unsigned>(bookmarks.size()));
  }

  // Toggle bookmark for the given page. Returns true if now starred, false if removed. A TXT page: its
  // number is all there is to find it by.
  bool toggle(uint16_t spineIndex, uint16_t pageNumber) { return toggle(spineIndex, pageNumber, StarAnchor{}); }

  // An EPUB page: a new star keeps `anchor`, what finds its text after a relayout (StarAnchoring::forPage).
  // Unstarring takes every star on the page: stars made under other layouts can come to rest on one page.
  // Returns true if the page is now starred; false when it was unstarred, or there was no room for one more, on the
  // heap or in the file (MAX_BOOKMARKS).
  bool toggle(uint16_t spineIndex, uint16_t pageNumber, StarAnchor anchor) {
    const size_t before = bookmarks.size();
    for (size_t i = before; i-- > 0;) {
      if (isOnPage(i, spineIndex, pageNumber)) eraseAt(i);
    }
    if (bookmarks.size() != before) {
      markDirty();
      return false;
    }
    // One more than a file holds, and every save would be refused from then on.
    if (before >= MAX_BOOKMARKS) {
      LOG_ERR("BKM", "No room for bookmark %u", static_cast<unsigned>(before + 1));
      return false;
    }
    // The count is the reader's own doing, but the growth asks through the throwing operator new.
    if (!heapReserveFor(bookmarks, 1) || !heapReserveFor(anchors, 1)) {
      LOG_ERR("BKM", "Not enough memory for bookmark %u", static_cast<unsigned>(before + 1));
      return false;
    }
    bookmarks.push_back(Bookmark{spineIndex, pageNumber, {}});
    anchors.push_back(std::move(anchor));
    markDirty();
    return true;
  }

  // Check if a page is starred.
  [[nodiscard]] bool has(uint16_t spineIndex, uint16_t pageNumber) const {
    for (size_t i = 0; i < bookmarks.size(); i++) {
      if (isOnPage(i, spineIndex, pageNumber)) return true;
    }
    return false;
  }

  // The first star with that number, if any: also one moveUnlaid() gave it to, which a jump names it by.
  [[nodiscard]] std::optional<size_t> indexOf(uint16_t spineIndex, uint16_t pageNumber) const {
    for (size_t i = 0; i < bookmarks.size(); i++) {
      if (bookmarks[i].spineIndex == spineIndex && bookmarks[i].pageNumber == pageNumber) return i;
    }
    return std::nullopt;
  }

  [[nodiscard]] const std::vector<Bookmark>& getAll() const { return bookmarks; }
  // Parallel to getAll().
  [[nodiscard]] const std::vector<StarAnchor>& getAnchors() const { return anchors; }
  [[nodiscard]] bool isEmpty() const { return bookmarks.empty(); }
  // False when load() could not read a file that is there: the list says nothing about the book, and save() is refused.
  [[nodiscard]] bool wasRead() const { return writable; }
  void markDirty() {
    dirty = true;
    refused = false;
  }
  // Changes not on the card: after save(), it failed.
  [[nodiscard]] bool isDirty() const { return dirty; }
  // A save would put something on the card: what an idle reader asks, pass after pass. So not a change the card has
  // refused already: it is due again with the next change, and save() itself still tries it.
  [[nodiscard]] bool isSaveDue() const { return dirty && writable && !refused; }
  // False when load() had too little heap for the file, and so shows none of it.
  [[nodiscard]] bool isWritable() const { return writable; }

  // The star's text is on `pageNumber` of the layout `layout`, which lays its chapter out in `pageCount` pages.
  void movePage(size_t index, uint16_t pageNumber, uint32_t layout, uint16_t pageCount) {
    if (index >= bookmarks.size()) return;
    bookmarks[index].pageNumber = pageNumber;
    anchors[index].layout = layout;
    anchors[index].pageCount = pageCount;
    markDirty();
  }

  // The star's text is known, in a chapter not laid out yet: a page of the old TXT reader (TxtStateMigration). Until
  // StarAnchoring::settleKnown() has the layout it gets a number that is no page (Bookmark::hasPage) and that no other
  // star of the chapter has, which it returns.
  uint16_t moveUnlaid(size_t index, uint16_t spineIndex, uint32_t offset, uint8_t format) {
    if (index >= bookmarks.size()) return 0;
    static_assert(UINT16_MAX - Bookmark::kFirstUnlaid + 1 >= MAX_BOOKMARKS);
    uint16_t number = Bookmark::kFirstUnlaid;
    for (size_t i = 0; i < bookmarks.size(); i++) {
      if (i != index && anchors[i].layout != 0 && !bookmarks[i].hasPage() && bookmarks[i].spineIndex == spineIndex) {
        number = std::max<uint16_t>(number, bookmarks[i].pageNumber + 1);
      }
    }
    bookmarks[index].spineIndex = spineIndex;
    movePage(index, number, StarAnchor::kNotLaidOut, 0);
    setOffset(index, offset, format);
    return number;
  }

  void setXPath(size_t index, std::string xpath) {
    if (index >= anchors.size()) return;
    anchors[index].xpath = std::move(xpath);
    markDirty();
  }

  // Where the star's text starts, counted under section format `format` (StarAnchor::offset).
  void setOffset(size_t index, uint32_t offset, uint8_t format) {
    if (index >= anchors.size()) return;
    StarAnchor& anchor = anchors[index];
    if (anchor.offset == offset && anchor.offsetFormat == format) return;
    anchor.offset = offset;
    anchor.offsetFormat = format;
    markDirty();
  }
  // Whether the star is on one of `pictures` pages with nothing but pictures before its text (StarAnchor::picture).
  void setPicture(size_t index, uint16_t picture, uint16_t pictures) {
    if (index >= anchors.size()) return;
    StarAnchor& anchor = anchors[index];
    if (anchor.picture == picture && anchor.pictures == pictures) return;
    anchor.picture = picture;
    anchor.pictures = pictures;
    markDirty();
  }
  // Session-only state (StarAnchor): nothing to save.
  void noteNameOwed(size_t index) {
    if (index < anchors.size()) anchors[index].nameOwed = true;
  }
  void noteNameTried(size_t index) {
    if (index < anchors.size()) anchors[index].nameOwed = false;
  }
  void noteMappingFailed(size_t index) {
    if (index < anchors.size()) anchors[index].mappingFailed = true;
  }

  // Set or clear the name for the bookmark at index. Empty name reverts to default label.
  void rename(size_t index, std::string name) {
    if (index >= bookmarks.size()) return;
    if (name.size() > MAX_NAME_LENGTH) name.resize(MAX_NAME_LENGTH);
    bookmarks[index].name = std::move(name);
    markDirty();
  }

  void removeAt(size_t index) {
    if (index >= bookmarks.size()) return;
    eraseAt(index);
    markDirty();
  }

  static constexpr uint16_t MAX_NAME_LENGTH = bookmark_file::kMaxNameBytes;

 private:
  static constexpr uint16_t MAX_BOOKMARKS = bookmark_file::kMaxStars;

  std::vector<Bookmark> bookmarks;
  std::vector<StarAnchor> anchors;
  std::string basePath;
  bool dirty = false;
  bool refused = false;  // the last save failed, and nothing has changed since
  bool writable = true;

  [[nodiscard]] std::string getFilePath() const { return bookmark_file::starsPath(basePath); }

  // The star is on that page. Not one whose number only stands in for a page (moveUnlaid()): the page that has the
  // number is not its own, and unstarring it there lost the star.
  [[nodiscard]] bool isOnPage(size_t index, uint16_t spineIndex, uint16_t pageNumber) const {
    return bookmarks[index].spineIndex == spineIndex && bookmarks[index].pageNumber == pageNumber &&
           anchors[index].layout != StarAnchor::kNotLaidOut;
  }

  void eraseAt(size_t index) {
    bookmarks.erase(bookmarks.begin() + static_cast<std::ptrdiff_t>(index));
    anchors.erase(anchors.begin() + static_cast<std::ptrdiff_t>(index));
  }
};
