#include "TxtStateMigration.h"

#include <Epub.h>
#include <Epub/Section.h>
#include <Epub/TextBook.h>
#include <HalStorage.h>
#include <Logging.h>
#include <RecordFile.h>

#include <algorithm>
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

// False when an old bookmark is still there: the file could not be read or written, or a place not found.
bool moveBookmarks(const Epub& epub, OldPages& pages, Jump* jump,
                   const std::function<void(const BookmarkStore&)>& moving) {
  BookmarkStore store;
  store.load(epub.getCachePath());
  if (!store.isWritable()) return false;
  bool all = true;
  size_t moved = 0;
  const Jump asked = jump != nullptr ? *jump : Jump{};
  for (size_t i = 0; i < store.getAll().size(); ++i) {
    const StarAnchor& anchor = store.getAnchors()[i];
    const Bookmark& old = store.getAll()[i];
    // Moved by 2.60.0-rc.1, which numbered such stars from 0 and so showed "p1": it has its place, and gets a number.
    const bool renumber = anchor.layout == StarAnchor::kNotLaidOut && old.hasPage();
    if (anchor.layout != 0 && !renumber) continue;
    const uint16_t oldPage = old.pageNumber;
    const bool isAsked = jump != nullptr && asked.spineIndex == old.spineIndex && asked.pageNumber == oldPage;
    const uint8_t format = renumber ? anchor.offsetFormat : Section::formatVersion();
    const auto place =
        renumber ? std::optional<Place>(Place{old.spineIndex, anchor.offset}) : placeOf(epub, pages.offsetOf(oldPage));
    if (!place) {
      all = false;
      continue;
    }
    // Its page is known when the chapter is laid out (StarAnchoring::settleKnown). Until then each star of the chapter
    // has a number of its own.
    const uint16_t number = store.moveUnlaid(i, place->spineIndex, place->visibleOffset, format);
    if (isAsked) *jump = {place->spineIndex, number};
    ++moved;
  }
  if (moved == 0) return all;
  moving(store);
  store.save();
  if (store.isDirty()) return false;
  LOG_INF("TXM", "%u bookmarks moved", static_cast<unsigned>(moved));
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

bool run(const Epub& epub, Jump* jump, const std::function<void(const BookmarkStore&)>& moving) {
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
