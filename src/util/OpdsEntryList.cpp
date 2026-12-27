#include "OpdsEntryList.h"

#include <FileReplace.h>
#include <HeapFit.h>
#include <Logging.h>

#include <algorithm>
#include <cstdio>

// The file, all integers little-endian:
//   per entry:  u8 type (OpdsEntryType), then the texts title | author | href | id | summary | imageHref,
//               u16 number of links, and per link the texts href | mimeType | formatKey | fileExtension
//   index:      u32 per row, where its entry starts
//   the search template, a text
//   Footer
// A text is a u16 length and its bytes.
namespace {

constexpr char kTag[] = "OPDS";
constexpr const char* kPath = OpdsScratch::kPage;
constexpr const char* kIndexPath = OpdsScratch::kPageIndex;
constexpr uint32_t kMagic = 0x4C44504F;  // "OPDL"
// Raise it when the layout changes: a kept root page of another version is fetched anew.
// Versions 1 and 2 were the JSON files <...>_disc.json.
constexpr uint32_t kVersion = 3;
// A text shorter than this is read without asking the heap first.
constexpr size_t kSmallText = 512;

struct Footer {
  uint32_t magic;
  uint32_t version;
  uint32_t indexAt;
  uint32_t count;
  uint32_t onlyNavigation;
};

template <typename T>
bool readPod(HalFile& file, T& value) {
  return file.read(&value, sizeof(value)) == static_cast<int>(sizeof(value));
}

// A text the heap has no block for stays empty; what follows it is read all the same.
bool readString(HalFile& file, std::string& text) {
  text.clear();
  uint16_t length = 0;
  if (!readPod(file, length)) return false;
  if (length == 0) return true;
  if (length >= kSmallText && !heapHasBlockFor(length + 1u)) {
    LOG_ERR(kTag, "No room for a text of %u bytes", static_cast<unsigned>(length));
    return file.seekSet(file.position() + length);
  }
  text.resize(length);
  return file.read(text.data(), length) == static_cast<int>(length);
}

bool readEntry(HalFile& file, OpdsEntry& entry) {
  uint8_t type = 0;
  uint16_t links = 0;
  if (!readPod(file, type) || !readString(file, entry.title) || !readString(file, entry.author) ||
      !readString(file, entry.href) || !readString(file, entry.id) || !readString(file, entry.summary) ||
      !readString(file, entry.imageHref) || !readPod(file, links)) {
    return false;
  }
  entry.type = static_cast<OpdsEntryType>(type);
  for (uint16_t i = 0; i < links; i++) {
    OpdsAcquisitionLink link;
    if (!readString(file, link.href) || !readString(file, link.mimeType) || !readString(file, link.formatKey) ||
        !readString(file, link.fileExtension)) {
      return false;
    }
    entry.acquisitionLinks.push_back(std::move(link));
  }
  return true;
}

}  // namespace

bool OpdsEntryList::begin() {
  clear();
  if (!Storage.openFileForWrite(kTag, kPath, entries_)) return false;
  if (!Storage.openFileForWrite(kTag, kIndexPath, index_)) {
    entries_.close();
    Storage.remove(kPath);
    return false;
  }
  offsetsHeld_ = 0;
  written_ = 0;
  added_ = 0;
  hasFront_ = false;
  failed_ = false;
  onlyNavigation_ = true;
  offersSearch_ = false;
  writing_ = true;
  return true;
}

void OpdsEntryList::put(const void* bytes, const size_t length) {
  if (failed_ || length == 0) return;
  failed_ = entries_.write(static_cast<const uint8_t*>(bytes), length) != length;
  written_ += length;
}

void OpdsEntryList::putString(const std::string& text) {
  if (text.size() > UINT16_MAX) {
    LOG_ERR(kTag, "Text cut from %u to %u bytes", static_cast<unsigned>(text.size()),
            static_cast<unsigned>(UINT16_MAX));
  }
  const auto length = static_cast<uint16_t>(std::min<size_t>(text.size(), UINT16_MAX));
  put(&length, sizeof(length));
  put(text.data(), length);
}

uint32_t OpdsEntryList::putEntry(const OpdsEntry& entry) {
  const uint32_t start = written_;
  const auto type = static_cast<uint8_t>(entry.type);
  put(&type, sizeof(type));
  putString(entry.title);
  putString(entry.author);
  putString(entry.href);
  putString(entry.id);
  putString(entry.summary);
  putString(entry.imageHref);
  const auto links = static_cast<uint16_t>(std::min<size_t>(entry.acquisitionLinks.size(), UINT16_MAX));
  put(&links, sizeof(links));
  for (uint16_t i = 0; i < links; i++) {
    const OpdsAcquisitionLink& link = entry.acquisitionLinks[i];
    putString(link.href);
    putString(link.mimeType);
    putString(link.formatKey);
    putString(link.fileExtension);
  }
  if (entry.type != OpdsEntryType::NAVIGATION) onlyNavigation_ = false;
  return start;
}

void OpdsEntryList::add(const OpdsEntry& entry) {
  if (!writing_ || failed_) return;
  offsets_[offsetsHeld_++] = putEntry(entry);
  added_++;
  if (offsetsHeld_ == kOffsetsHeld) flushOffsets();
}

void OpdsEntryList::addInFront(const OpdsEntry& entry) {
  if (!writing_ || failed_) return;
  frontAt_ = putEntry(entry);
  hasFront_ = true;
}

void OpdsEntryList::flushOffsets() {
  const size_t bytes = offsetsHeld_ * sizeof(offsets_[0]);
  if (bytes > 0 && index_.write(reinterpret_cast<const uint8_t*>(offsets_), bytes) != bytes) failed_ = true;
  offsetsHeld_ = 0;
}

// The index file behind the entries, so that the list is one file.
bool OpdsEntryList::takeIndexIn() {
  if (hasFront_) put(&frontAt_, sizeof(frontAt_));
  HalFile index;
  if (!Storage.openFileForRead(kTag, kIndexPath, index)) return false;
  for (uint32_t left = added_; left > 0 && !failed_;) {
    const auto part = static_cast<uint32_t>(std::min<size_t>(left, kOffsetsHeld));
    const size_t bytes = part * sizeof(offsets_[0]);
    if (index.read(offsets_, bytes) != static_cast<int>(bytes)) return false;
    put(offsets_, bytes);
    left -= part;
  }
  return !failed_;
}

void OpdsEntryList::stopWriting() {
  if (!writing_) return;
  writing_ = false;
  if (!entries_.close()) failed_ = true;
  Storage.remove(kIndexPath);
}

bool OpdsEntryList::finish(const std::string& searchTemplate) {
  if (!writing_) return false;
  flushOffsets();
  if (!index_.close()) failed_ = true;
  Footer footer{kMagic, kVersion, written_, added_ + (hasFront_ ? 1u : 0u), onlyNavigation_ ? 1u : 0u};
  if (!failed_ && !takeIndexIn()) failed_ = true;
  putString(searchTemplate);
  put(&footer, sizeof(footer));
  stopWriting();
  if (failed_) {
    LOG_ERR(kTag, "The card did not take a page of %u entries", static_cast<unsigned>(footer.count));
    Storage.remove(kPath);
    return false;
  }
  offersSearch_ = !searchTemplate.empty();
  indexAt_ = footer.indexAt;
  count_ = footer.count;
  return true;
}

void OpdsEntryList::clear() {
  count_ = 0;
  if (writing_) {
    index_.close();
    stopWriting();
  }
  for (const char* path : {kPath, kIndexPath}) {
    if (Storage.exists(path)) Storage.remove(path);
  }
}

bool OpdsEntryList::saveTo(const std::string& path) const { return Storage.copyFile(kTag, kPath, path.c_str()); }

bool OpdsEntryList::loadFrom(const std::string& path, std::string& searchTemplate) {
  clear();
  if (!Storage.copyFile(kTag, path, kPath)) return false;

  HalFile file;
  Footer footer{};
  bool good = Storage.openFileForRead(kTag, kPath, file);
  if (good) {
    const uint64_t bytes = file.fileSize();
    good = bytes > sizeof(footer) && file.seekSet(static_cast<size_t>(bytes - sizeof(footer))) &&
           readPod(file, footer) && footer.magic == kMagic && footer.version == kVersion;
    const uint64_t templateAt = uint64_t{footer.indexAt} + uint64_t{footer.count} * sizeof(uint32_t);
    good = good && templateAt < bytes - sizeof(footer) && file.seekSet(static_cast<size_t>(templateAt)) &&
           readString(file, searchTemplate) && file.position() == bytes - sizeof(footer);
    file.close();
  }
  if (!good) {
    LOG_ERR(kTag, "Not a catalog page this firmware reads: %s", path.c_str());
    searchTemplate.clear();
    clear();
    return false;
  }
  onlyNavigation_ = footer.onlyNavigation != 0;
  offersSearch_ = !searchTemplate.empty();
  indexAt_ = footer.indexAt;
  count_ = footer.count;
  return true;
}

OpdsEntryList::Reader::Reader(const OpdsEntryList& list) : count_(list.count_), indexAt_(list.indexAt_) {
  if (count_ > 0 && !Storage.openFileForRead(kTag, kPath, file_)) count_ = 0;
}

OpdsEntry OpdsEntryList::Reader::at(const size_t row) {
  if (row >= count_) return {};
  OpdsEntry entry;
  uint32_t start = 0;
  if (!file_.seekSet(indexAt_ + row * sizeof(start)) || !readPod(file_, start) || !file_.seekSet(start) ||
      !readEntry(file_, entry)) {
    LOG_ERR(kTag, "Entry %u could not be read", static_cast<unsigned>(row));
    return {};
  }
  return entry;
}

namespace OpdsRootPage {
namespace {

// "/.crosspoint/opds_<FNV-1a of the catalog's URL>_disc" and what `ending` says.
std::string pathFor(const std::string& serverUrl, const char* ending) {
  uint32_t hash = 2166136261u;
  for (const unsigned char c : serverUrl) {
    hash ^= c;
    hash *= 16777619u;
  }
  char path[48];
  snprintf(path, sizeof(path), "/.crosspoint/opds_%08lx_disc%s", static_cast<unsigned long>(hash), ending);
  return path;
}

}  // namespace

void keep(const std::string& serverUrl, const OpdsEntryList& list) {
  if (list.empty() && !list.offersSearch()) return;
  const std::string path = pathFor(serverUrl, ".bin");
  const std::string older = pathFor(serverUrl, ".json");
  if (Storage.exists(older.c_str())) Storage.remove(older.c_str());

  if (!list.onlyNavigation()) {
    FileReplace::removeOwn(path.c_str());
    return;
  }
  Storage.mkdir("/.crosspoint");
  const std::string part = pathFor(serverUrl, ".part");
  if (!list.saveTo(part)) return;  // copyFile() leaves nothing behind
  if (!FileReplace::replaceOwn(part.c_str(), path.c_str())) Storage.remove(part.c_str());
}

bool open(const std::string& serverUrl, OpdsEntryList& list, std::string& searchTemplate) {
  const std::string path = pathFor(serverUrl, ".bin");
  if (!Storage.exists(path.c_str()) && !FileReplace::recover(path.c_str())) return false;
  return list.loadFrom(path, searchTemplate);
}

}  // namespace OpdsRootPage
