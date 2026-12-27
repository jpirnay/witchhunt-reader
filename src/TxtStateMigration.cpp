#include "TxtStateMigration.h"

#include <Epub.h>
#include <Epub/Section.h>
#include <Epub/TextBook.h>
#include <FailedSaves.h>
#include <HalStorage.h>
#include <Logging.h>
#include <RecordFile.h>

#include <algorithm>
#include <bitset>
#include <cstring>
#include <optional>
#include <string>

#include "BookmarkFile.h"
#include "BookmarkStore.h"
#include "activities/reader/EpubProgressRecord.h"
#include "activities/reader/LineIndexHeader.h"

namespace TxtStateMigration {

namespace {

constexpr size_t kOldProgressBytes = 7;

// Where the old pages start in the file: from index.bin, or, with none, by the one page progress.bin has both the
// number and the offset of.
class OldPages {
 public:
  OldPages(const std::string& indexPath, const uint32_t fileSize, const BookFormat format)
      : fileSize_(fileSize), recordBytes_(recordBytesOf(format)) {
    const bool isMarkdown = format == BookFormat::Markdown;
    const uint32_t magic = isMarkdown ? LineIndexHeader::MD_MAGIC : LineIndexHeader::TXT_MAGIC;
    const uint8_t version = isMarkdown ? LineIndexHeader::MD_VERSION : LineIndexHeader::TXT_VERSION;
    switch (Storage.lookUp(indexPath.c_str())) {
      case HalStorage::Found::No:
        return;
      case HalStorage::Found::Unknown:
        unread_ = true;
        return;
      case HalStorage::Found::Yes:
        break;
    }
    if (!Storage.openFileForRead("TXM", indexPath, index_)) {
      unread_ = true;
      return;
    }
    uint32_t pages = 0;
    uint32_t indexedSize = 0;
    if (LineIndexHeader::readPageCount(index_, magic, version, pages) && index_.seek(kFileSizeOffset) &&
        bookmark_file::readPod(index_, indexedSize) && indexedSize == fileSize) {
      pages_ = pages;
    }
  }
  // The index is there and cannot be read.
  [[nodiscard]] bool unread() const { return unread_; }
  void known(const uint32_t page, const uint32_t offset) {
    knownPage_ = page;
    knownOffset_ = offset;
  }
  uint32_t offsetOf(const uint32_t page) {
    uint32_t offset = 0;
    if (page < pages_ && index_.seek(kRecordsStart + size_t{page} * recordBytes_) &&
        bookmark_file::readPod(index_, offset)) {
      return clamp(offset);
    }
    return knownPage_ == 0 ? 0 : clamp(uint64_t{knownOffset_} * page / knownPage_);
  }

 private:
  static constexpr size_t kFileSizeOffset = sizeof(uint32_t) + sizeof(uint8_t);
  static constexpr size_t kRecordsStart = LineIndexHeader::PAGE_COUNT_OFFSET + sizeof(uint32_t);

  static constexpr size_t recordBytesOf(const BookFormat format) {
    return format == BookFormat::Markdown ? LineIndexHeader::MD_RECORD_BYTES : LineIndexHeader::TXT_RECORD_BYTES;
  }

  [[nodiscard]] uint32_t clamp(const uint64_t offset) const {
    return static_cast<uint32_t>(std::min<uint64_t>(offset, fileSize_ == 0 ? 0 : fileSize_ - 1));
  }

  const uint32_t fileSize_;
  const size_t recordBytes_;
  FsFile index_;
  uint32_t pages_ = 0;
  bool unread_ = false;
  uint32_t knownPage_ = 0;
  uint32_t knownOffset_ = 0;
};

struct Place {
  uint16_t spineIndex = 0;
  uint32_t visibleOffset = 0;
};

// The chapter an offset in the file is in, and where in the chapter's text: at its start when `orChapter` is set and
// the text could not be read.
std::optional<Place> placeOf(const Epub& epub, const uint32_t offset, const bool orChapter = false) {
  txt_source::Range range;
  int low = 0;
  int high = epub.getSpineItemsCount() - 1;
  while (low < high) {
    const int middle = low + (high - low + 1) / 2;
    if (!txt_source::parseHref(epub.getSpineItem(middle).href, range)) return std::nullopt;
    if (range.begin <= offset) {
      low = middle;
    } else {
      high = middle - 1;
    }
  }
  Place place;
  place.spineIndex = static_cast<uint16_t>(low);
  if (!txt_source::parseHref(epub.getSpineItem(low).href, range)) return std::nullopt;
  range.end = std::clamp(offset, range.begin, range.end);
  if (!epub.txtBook()->visibleBytes(range, &place.visibleOffset)) {
    if (!orChapter) return std::nullopt;
    place.visibleOffset = 0;
  }
  return place;
}

struct OldProgress {
  uint32_t page = 0;
  std::optional<uint32_t> offset;
  uint8_t percent = 0;
};

std::optional<OldProgress> oldProgress(const uint8_t* data, const size_t got, const uint32_t fileSize) {
  if (got < 2 || got > kOldProgressBytes) return std::nullopt;
  OldProgress old;
  old.page = static_cast<uint32_t>(data[0]) | (static_cast<uint32_t>(data[1]) << 8);
  if (got == kOldProgressBytes) {
    uint32_t offset = 0;
    memcpy(&offset, data + 2, sizeof(offset));  // little-endian on every target
    if (offset < fileSize || offset == 0) old.offset = offset;
    old.percent = std::min<uint8_t>(data[6], 100);
  }
  return old;
}

// What a bookmark goes by until its chapter is laid out and its page known (StarAnchoring::settleKnown): no two of a
// book have the same. There are as many as the old readers kept bookmarks.
class UnlaidNumbers {
 public:
  void take(const uint16_t number) {
    if (!Bookmark::isPage(number)) taken_.set(number - Bookmark::kFirstUnlaid);
  }
  // None left: that bookmark waits until some of the others have their pages.
  std::optional<uint16_t> next() {
    while (next_ < taken_.size() && taken_.test(next_)) ++next_;
    if (next_ == taken_.size()) return std::nullopt;
    return static_cast<uint16_t>(Bookmark::kFirstUnlaid + next_++);
  }

 private:
  std::bitset<UINT16_MAX - Bookmark::kFirstUnlaid + 1> taken_;
  size_t next_ = 0;
};

// Moved by 2.60.0-rc.1, which numbered such stars from 0 and so showed "p1": it has its place, and gets a number.
bool needsNumberOnly(const Bookmark& star, const StarAnchor& anchor) {
  return anchor.layout == StarAnchor::kNotLaidOut && star.hasPage();
}

// False when an old bookmark is still there: the file could not be read or written, or a place not found.
bool moveBookmarks(const Epub& epub, OldPages& pages, Jump* jump, const std::function<void()>& moving) {
  BookmarkStore store;
  store.load(epub.getCachePath());
  if (!store.wasRead()) return false;
  UnlaidNumbers numbers;
  bool isAny = false;
  if (!store.forEach([&](size_t, const Bookmark& star, const StarAnchor& anchor) {
        isAny = isAny || anchor.layout == 0 || needsNumberOnly(star, anchor);
        numbers.take(star.pageNumber);
        return true;
      })) {
    return false;
  }
  if (!isAny) return true;

  bool all = true;
  size_t moved = 0;
  std::optional<Jump> newJump;
  store.beforeWriting(moving);
  const auto written = store.change([&](size_t, Bookmark& star, StarAnchor& anchor) {
    const bool renumber = needsNumberOnly(star, anchor);
    if (anchor.layout != 0 && !renumber) return BookmarkStore::Edit::None;
    const auto place = renumber ? std::optional<Place>(Place{star.spineIndex, anchor.offset})
                                : placeOf(epub, pages.offsetOf(star.pageNumber));
    const auto number = place ? numbers.next() : std::nullopt;
    if (!number) {
      all = false;
      return BookmarkStore::Edit::None;
    }
    if (jump != nullptr && jump->spineIndex == star.spineIndex && jump->pageNumber == star.pageNumber) {
      newJump = Jump{place->spineIndex, *number};
    }
    star.spineIndex = place->spineIndex;
    star.pageNumber = *number;
    if (!renumber) {
      anchor = StarAnchor{};
      anchor.layout = StarAnchor::kNotLaidOut;
      anchor.offset = place->visibleOffset;
      anchor.offsetFormat = Section::formatVersion();
    }
    ++moved;
    return BookmarkStore::Edit::Changed;
  });
  if (written == BookmarkStore::Written::No) {
    FailedSaves::note();  // no screen asked for this
    return false;
  }
  if (newJump) *jump = *newJump;
  if (moved > 0) LOG_INF("TXM", "%u bookmarks moved", static_cast<unsigned>(moved));
  return all;
}

bool moveProgress(const Epub& epub, OldPages& pages, const OldProgress& old, const std::string& path) {
  const uint32_t offset = old.offset ? *old.offset : pages.offsetOf(old.page);
  // The reader writes its own record over this one before long, so there is no second try: rather the chapter's start.
  const auto place = placeOf(epub, offset, true);
  if (!place) return false;
  EpubProgressRecord record;
  record.spineIndex = place->spineIndex;
  record.percent = old.percent;
  record.visibleOffset = place->visibleOffset;
  uint8_t data[EpubProgressRecord::kMaxSize] = {};
  const size_t size = record.encode(data, epub.format());
  // RecordFile, which writes over the old record, only where there is no room for a second file: cut short, it can
  // leave the new one at the old one's length, and so in the old form.
  const auto write = [&](bookmark_file::CardOut& file) { return file.write(data, size) == size; };
  if (!bookmark_file::replaceFile("TXM", path, write) && !RecordFile::write("TXM", path, data, size)) return false;
  LOG_INF("TXM", "Progress moved: byte %u is spine %u, offset %u", static_cast<unsigned>(offset),
          static_cast<unsigned>(place->spineIndex), static_cast<unsigned>(place->visibleOffset));
  return true;
}

}  // namespace

bool run(const Epub& epub, Jump* jump, const std::function<void()>& moving) {
  const std::string progressPath = epub.getCachePath() + "/progress.bin";
  const std::string indexPath = epub.getCachePath() + "/index.bin";
  if (epub.txtBook() == nullptr) return true;
  const uint32_t fileSize = epub.txtBook()->fileSize();
  // A text that could not be opened: every place would come out as its start, written over the old one.
  if (fileSize == 0) return true;
  FileReplace::recover(progressPath.c_str());

  bool done = true;
  {
    OldPages pages(indexPath, fileSize, epub.format());
    uint8_t data[kOldProgressBytes + 1];
    size_t size = 0;
    if (RecordFile::read("TXM", progressPath, data, sizeof(data), size) == RecordFile::Read::Unread || pages.unread()) {
      LOG_ERR("TXM", "The reading state cannot be read now: left as it is");
      return false;
    }
    const auto progress = oldProgress(data, size, fileSize);
    if (progress && progress->offset) pages.known(progress->page, *progress->offset);
    done = moveBookmarks(epub, pages, jump, moving);
    // Bookmarks that could not be saved go by index.bin at the next open. With none they lose what they went by here,
    // and come out at the start. Keeping the old record for them would not help: the reader soon writes its own.
    if (progress && !moveProgress(epub, pages, *progress, progressPath)) done = false;
  }
  if (!done) {
    LOG_ERR("TXM", "Not all of the reading state could be moved: %s", epub.getPath().c_str());
  } else if (Storage.exists(indexPath.c_str())) {
    Storage.remove(indexPath.c_str());
  }
  return true;
}

}  // namespace TxtStateMigration
