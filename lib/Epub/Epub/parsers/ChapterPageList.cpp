#include "ChapterPageList.h"

#include <BufferedFileIO.h>
#include <FsHelpers.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <utility>

#include "../HashUtils.h"

namespace {
// Calls fn(byte, bit) for each of the four bits an id has in a filter of `bytes`; ends with the first false.
template <typename Fn>
bool everyBitOf(const std::string& id, const size_t bytes, Fn&& fn) {
  const uint64_t hash = HashUtils::fnvHash64(id);
  for (int i = 0; i < 4; ++i) {
    const size_t bit = static_cast<uint16_t>(hash >> (16 * i)) % (bytes * 8);
    if (!fn(bit / 8, static_cast<uint8_t>(1u << (bit % 8)))) return false;
  }
  return true;
}
}  // namespace

void ChapterPageList::open(const std::string& cachePath, const std::string& href, const std::string& carriedHref) {
  const std::string path = cachePath + "/pagelist.bin";
  if (!Storage.exists(path.c_str()) || !Storage.openFileForRead("EHP", path, file_)) return;
  href_ = href;
  carriedHref_ = carriedHref;
  // A card that failed for a moment is asked once more: the chapter is stored with the labels it finds here.
  if (!readAll() && !readAll()) LOG_ERR("EHP", "pagelist.bin cannot be read to its end");
  if (end_ == 0) file_.close();
}

bool ChapterPageList::readAll() {
  if (!file_.seek(0)) return false;
  // The whole list is read at every build for this chapter's entries, six reads an entry: through a window.
  uint8_t window[512];
  serialization::BufferedFileReader in(file_, window, sizeof(window));
  uint16_t count = 0;
  if (!in.readPod(count)) return false;
  std::string label;
  for (uint16_t i = 0; i < count; i++) {
    const uint32_t at = in.position();
    if (!in.readString(entryHref_) || !in.readString(entryId_) || !in.readString(label)) return false;
    if (!isOurs(entryHref_)) continue;
    if (entryId_.empty()) {
      if (startLabel_.empty()) startLabel_ = label;
      continue;
    }
    entryId_ = FsHelpers::placeName(std::move(entryId_));
    if (end_ == 0) {
      first_ = next_ = at;
      filterBytes_ = std::clamp<size_t>(file_.size() / 32, 64, 2048);
      filter_ = makeUniqueNoThrow<uint8_t[]>(filterBytes_);
    }
    end_ = in.position();
    if (filter_) {
      everyBitOf(entryId_, filterBytes_, [this](const size_t byte, const uint8_t bit) {
        filter_[byte] |= bit;
        return true;
      });
    }
  }
  return true;
}

bool ChapterPageList::find(const std::string& id, std::string& label) {
  if (end_ == 0) return false;
  if (filter_ && !everyBitOf(id, filterBytes_,
                             [this](const size_t byte, const uint8_t bit) { return (filter_[byte] & bit) != 0; })) {
    return false;
  }
  // A card that failed for a moment is asked once more.
  Found found = Found::CardError;
  for (int attempt = 0; attempt < 2 && found == Found::CardError; ++attempt) {
    const uint32_t start = next_;
    found = search(id, start, end_, label);
    if (found == Found::No) found = search(id, first_, start, label);
  }
  if (found == Found::CardError) LOG_ERR("EHP", "pagelist.bin cannot be read: no printed page at #%s", id.c_str());
  return found == Found::Yes;
}

ChapterPageList::Found ChapterPageList::search(const std::string& id, const uint32_t from, const uint32_t to,
                                               std::string& label) {
  if (from >= to) return Found::No;
  if (!file_.seek(from)) return Found::CardError;
  uint8_t window[256];
  serialization::BufferedFileReader in(file_, window, sizeof(window));
  while (in.position() < to) {
    if (!in.readString(entryHref_) || !in.readString(entryId_) || !in.readString(label)) return Found::CardError;
    entryId_ = FsHelpers::placeName(std::move(entryId_));
    if (entryId_ != id || !isOurs(entryHref_)) continue;
    next_ = in.position();
    return Found::Yes;
  }
  return Found::No;
}
