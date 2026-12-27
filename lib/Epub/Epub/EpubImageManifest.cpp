#include "EpubImageManifest.h"

#include <Arduino.h>
#include <BufferedFileIO.h>
#include <BuildArena.h>
#include <FileReplace.h>
#include <FsHelpers.h>
#include <HalStorage.h>
#include <HeapFit.h>
#include <InflateReader.h>
#include <Logging.h>
#include <Memory.h>
#include <Serialization.h>

#include <algorithm>
#include <cstring>

#include "HashUtils.h"
#include "ImageFormatDetector.h"
#include "converters/GifToFramebufferConverter.h"
#include "converters/JpegToFramebufferConverter.h"
#include "converters/PngToFramebufferConverter.h"

namespace {
constexpr const char* kImagesBinFile = "/images.bin";
constexpr const char* kImagesTempFile = "/images.bin.tmp";
constexpr const char* kPendingFile = "/images.pending";
constexpr const char* kPendingTempFile = "/images.pending.tmp";
// Enough to find any PNG IHDR chunk or GIF logical-screen header, and the SOF of a JPEG that
// carries no more than a thumbnail's worth of metadata. Anything larger is deferred to a
// streaming walk (see resolve()).
constexpr size_t kHeaderBufSize = 4 * 1024;
// Compressed-side read chunk of the streaming walk; the walk's other cost is the inflate ring.
constexpr size_t kWalkChunkBytes = 512;
// walkEntry's arena test for the whole-entry stage, at InflateReader's largest ring: the 32 * 1024 is the cap
// InflateReader::ringSizeFor() puts on a ring (min(32 KB, max(size, 512))); it is not a constant there to name, so a
// change to that cap must change this line too.
static_assert(kWalkChunkBytes + 32 * 1024 + 2 * alignof(std::max_align_t) <= EpubImageManifest::kWalkArenaReserve,
              "the line objects' reserve must hold the walk's largest stage");
// Largest-free-block readings land a few bytes under the round number (allocator bookkeeping),
// so the walk gate does not sit exactly on the ring size.
constexpr size_t kWalkHeapSlack = 64;
// images.bin: the version, the number of records, and those.
constexpr uint32_t kStoredHeaderBytes = 1 + 2;
constexpr size_t kRecordBytes = 12;
// images.pending, for each picture: its key and what the ZIP's directory says of its entry, so that the walk need not
// look for it again.
constexpr size_t kPendingRecordBytes = 8 + 2 + 4 + 4 + 4;

// The buffers of a merge, one for each of its two files: the card's own holds one sector for both, and would go back
// and forth. The card takes several sectors in about the time of one, so they are large where there is room for a
// moment: in the build's arena, else in a heap that has twice as much. 3,000 images, 36 KB, were 72 reads and 72 writes
// with the small ones, for each merge.
class MergeBuffers {
 public:
  explicit MergeBuffers(BuildArena* const arena) {
    if (arena != nullptr && arena->valid()) {
      block_ = arena->reserveBlock();
      base_ = static_cast<uint8_t*>(arena->alloc(2 * kLargeBytes));
      if (base_ != nullptr) {
        arena_ = arena;
        return;
      }
      arena->release(block_);
    }
    if (!heapHasBlockFor(4 * kLargeBytes)) size_ = kSmallBytes;
    heap_ = makeUniqueNoThrow<uint8_t[]>(2 * size_);
    base_ = heap_.get();  // none: straight to the files
  }
  ~MergeBuffers() {
    if (arena_ != nullptr) arena_->release(block_);
  }
  MergeBuffers(const MergeBuffers&) = delete;
  MergeBuffers& operator=(const MergeBuffers&) = delete;

  uint8_t* reading() const { return base_; }
  uint8_t* writing() const { return base_ != nullptr ? base_ + size_ : nullptr; }
  size_t size() const { return size_; }

 private:
  static constexpr size_t kLargeBytes = 4096;
  static constexpr size_t kSmallBytes = 512;

  BuildArena* arena_ = nullptr;
  BuildArena::Block block_;
  std::unique_ptr<uint8_t[]> heap_;
  uint8_t* base_ = nullptr;
  size_t size_ = kLargeBytes;
};

// Parse image dimensions by detecting format and delegating to the appropriate converter.
// needMore (JPEG only) reports a header that continues past the buffer, as distinct from one
// that cannot be read at all.
bool parseImageDimensions(const uint8_t* buf, size_t n, ImageDimensions& dims, bool* needMore) {
  *needMore = false;
  const auto fmt = ImageFormatDetector::detect(buf, n);
  switch (fmt) {
    case ImageFormatDetector::Format::Jpeg:
      return JpegToFramebufferConverter::getDimensionsFromBuffer(buf, n, dims, nullptr, needMore);
    case ImageFormatDetector::Format::Png:
      return PngToFramebufferConverter::getDimensionsFromBuffer(buf, n, dims);
    case ImageFormatDetector::Format::Gif:
      return GifToFramebufferConverter::getDimensionsFromBuffer(buf, n, dims);
    case ImageFormatDetector::Format::Unknown:
      return false;
  }
  return false;
}

// Pending-file record I/O. Fixed layout, little-endian pods, no strings.
bool writePending(FsFile& f, const uint64_t key, const ZipFile::FileStatSlim& stat) {
  const auto put = [&f](const auto& value) { return f.write(&value, sizeof(value)) == sizeof(value); };
  return put(key) && put(stat.method) && put(stat.compressedSize) && put(stat.uncompressedSize) &&
         put(stat.localHeaderOffset);
}

// No: the queue is at its end. Unknown: the card did not give the next record, asked twice. The file then stays where
// it is and still says that there is more to read, so a caller that went on would never come to the end.
HalStorage::Found readPending(FsFile& f, uint64_t& key, ZipFile::FileStatSlim& stat) {
  uint8_t record[kPendingRecordBytes];
  if (f.available() < static_cast<int>(sizeof(record))) return HalStorage::Found::No;
  const size_t start = f.position();
  if (f.read(record, sizeof(record)) != static_cast<int>(sizeof(record)) &&
      (!f.seek(start) || f.read(record, sizeof(record)) != static_cast<int>(sizeof(record)))) {
    LOG_ERR("IMF", "images.pending: card error at %u", static_cast<unsigned>(start));
    return HalStorage::Found::Unknown;
  }
  const uint8_t* at = record;
  const auto take = [&at](auto& value) {
    memcpy(&value, at, sizeof(value));
    at += sizeof(value);
  };
  take(key);
  take(stat.method);
  take(stat.compressedSize);
  take(stat.uncompressedSize);
  take(stat.localHeaderOffset);
  return HalStorage::Found::Yes;
}
}  // namespace

uint64_t EpubImageManifest::keyFor(const std::string& epubEntryPath) { return HashUtils::fnvHash64(epubEntryPath); }

std::string EpubImageManifest::pendingPath() const { return cachePath_ + kPendingFile; }

bool EpubImageManifest::load(const std::string& cachePath) {
  loaded_ = false;
  closeHandles();
  storedCount_ = 0;
  added_.reset();
  addedRoom_ = 0;
  addedCount_ = 0;
  mergeRefused_ = false;
  pendingLive_ = 0;
  pendingCardError_ = false;
  cachePath_ = cachePath;
  // Drop any ZipFile bound to a previous book; resolve() lazily recreates it.
  resolveZip_.reset();
  resolveEpubPath_.clear();

  const std::string path = cachePath + kImagesBinFile;
  // A card that failed for a moment is asked once more: what is taken for no list is overwritten by the first merge,
  // and every image's header is read again.
  for (int attempt = 0; attempt < 2; ++attempt) {
    FsFile f;
    if (!Storage.openFileForRead("IMF", path, f)) {
      if (Storage.lookUp(path.c_str()) == HalStorage::Found::No && !FileReplace::recover(path.c_str())) break;
      continue;
    }
    const size_t size = f.size();
    uint8_t header[kStoredHeaderBytes];
    const bool whole = size >= sizeof(header);
    const bool read = whole && f.read(header, sizeof(header)) == static_cast<int>(sizeof(header));
    f.close();
    if (whole && !read) continue;
    if (!whole || header[0] != VERSION) break;  // a stale format
    uint16_t count = 0;
    memcpy(&count, header + 1, sizeof(count));
    // Of a corrupt/truncated images.bin nothing is used: a count that cannot fit in the bytes left in the file is
    // garbage, and a bad header means the rest is untrustworthy too. The next merge overwrites it.
    const size_t maxPlausible = (size - sizeof(header)) / kRecordBytes;
    if (count > maxPlausible) {
      LOG_ERR("IMF", "images.bin count %u exceeds file capacity %u; ignoring cache", count,
              static_cast<unsigned>(maxPlausible));
      count = 0;
    }
    storedCount_ = count;
    break;
  }

  // The queue's length. The records resolved inline are out of it since the end of their build (resolvePending).
  const std::string queue = pendingPath();
  FsFile pf;
  if (Storage.openFileForRead("IMF", queue, pf) ||
      (FileReplace::recover(queue.c_str()) && Storage.openFileForRead("IMF", queue, pf))) {
    pendingLive_ = static_cast<uint16_t>(std::min<size_t>(UINT16_MAX, pf.size() / kPendingRecordBytes));
    pf.close();
  }
  loaded_ = true;
  LOG_DBG("IMF", "Loaded image manifest: %u entries, %u pending", static_cast<unsigned>(storedCount_),
          static_cast<unsigned>(pendingLive_));
  return true;
}

std::optional<EpubImageManifest::Record> EpubImageManifest::findRecord(const uint64_t key) {
  Record* const last = added_.get() + addedCount_;
  const Record* const it =
      std::lower_bound(added_.get(), last, key, [](const Record& r, const uint64_t k) { return keyOf(r) < k; });
  if (it != last && keyOf(*it) == key) return *it;
  for (uint8_t i = 0; i < recentCount_; ++i) {
    if (keyOf(recent_[i]) == key) return recent_[i];
  }
  const auto found = findStored(key);
  if (found) keepRecent(*found);
  return found;
}

void EpubImageManifest::keepRecent(const Record& record) {
  if (!recent_) recent_ = makeUniqueNoThrow<Record[]>(kRecentRecords);
  if (!recent_) return;  // looked up on the card each time
  recent_[recentNext_] = record;
  recentNext_ = (recentNext_ + 1) % kRecentRecords;
  recentCount_ = std::min<uint8_t>(recentCount_ + 1, kRecentRecords);
}

std::optional<EpubImageManifest::Record> EpubImageManifest::findStored(const uint64_t key) {
  if (storedCount_ == 0) return std::nullopt;
  // A card that failed for a moment is asked once more. Given up, the picture's header is read anew from the EPUB.
  for (int attempt = 0; attempt < 2; ++attempt) {
    if (!stored_ && !Storage.openFileForRead("IMF", cachePath_ + kImagesBinFile, stored_)) continue;
    bool cardError = false;
    const auto found = searchStored(key, cardError);
    if (!cardError) return found;
    stored_.close();
  }
  LOG_ERR("IMF", "images.bin: a record cannot be read, card error");
  return std::nullopt;
}

std::optional<EpubImageManifest::Record> EpubImageManifest::searchStored(const uint64_t key, bool& cardError) {
  static_assert(sizeof(Record) == kRecordBytes);
  // The record is among [low, high), its key between the two beside those. The keys are hashes, spread evenly: every
  // other step goes to where the key would stand among them. Of 1,000 records that reads five on average, in two or
  // three sectors of the card, where halving alone reads ten.
  uint32_t low = 0;
  uint32_t high = storedCount_;
  uint64_t lowKey = 0;
  uint64_t highKey = UINT64_MAX;
  for (bool byKey = true; low < high; byKey = !byKey) {
    uint32_t at = low + (high - low) / 2;
    if (byKey)
      at = low + static_cast<uint32_t>(((key - lowKey) >> 32) * (high - low) / (((highKey - lowKey) >> 32) + 1));
    Record r;
    if (!stored_.seek(kStoredHeaderBytes + at * kRecordBytes) ||
        stored_.read(&r, kRecordBytes) != static_cast<int>(kRecordBytes)) {
      cardError = true;
      return std::nullopt;
    }
    const uint64_t found = keyOf(r);
    if (found == key) return r;
    if (found < key) {
      low = at + 1;
      lowKey = found;
    } else {
      high = at;
      highKey = found;
    }
  }
  return std::nullopt;
}

bool EpubImageManifest::find(const std::string& epubEntryPath, ImageDimensions& out) {
  const auto r = findRecord(keyFor(epubEntryPath));
  if (!r) return false;
  out.width = r->width;
  out.height = r->height;
  return true;
}

bool EpubImageManifest::insertEntry(const uint64_t key, const ImageDimensions& dims, BuildArena* const scratch) {
  for (const uint16_t room : {kAddedRecords, kFewAddedRecords}) {
    if (added_) break;
    added_ = makeUniqueNoThrow<Record[]>(room);
    addedRoom_ = room;
  }
  if (!added_ || !makeRoom(scratch)) {
    LOG_ERR("IMF", "No room to remember image %u of this book; resolved for this build only",
            static_cast<unsigned>(entryCount() + 1));
    return false;
  }
  // Insert keeping them sorted, for findRecord() and the merge.
  Record* const first = added_.get();
  Record* const pos =
      std::lower_bound(first, first + addedCount_, key, [](const Record& r, const uint64_t k) { return keyOf(r) < k; });
  if (pos == first + addedCount_ || keyOf(*pos) != key) {  // else re-resolved: keep one record per image
    memmove(pos + 1, pos, static_cast<size_t>((first + addedCount_) - pos) * sizeof(Record));
    ++addedCount_;
  }
  *pos = {static_cast<uint32_t>(key), static_cast<uint32_t>(key >> 32), dims.width, dims.height};
  return true;
}

bool EpubImageManifest::makeRoom(BuildArena* const scratch) {
  if (!added_ || addedCount_ < addedRoom_) return true;
  // A merge the card refused is not tried again for every further image of the build: each reads the list anew.
  if (!mergeRefused_) mergeRefused_ = !mergeAdded(scratch);
  return !mergeRefused_;
}

bool EpubImageManifest::mergeAdded(BuildArena* const scratch) {
  if (addedCount_ == 0) return true;
  if (stored_) stored_.close();
  const std::string path = cachePath_ + kImagesBinFile;
  const std::string temp = cachePath_ + kImagesTempFile;
  uint32_t count = 0;
  bool ok = false;
  {
    const MergeBuffers buffers(scratch);
    FsFile in;
    FsFile out;
    if (storedCount_ > 0 && (!Storage.openFileForRead("IMF", path, in) || !in.seek(kStoredHeaderBytes))) return false;
    if (!Storage.openFileForWrite("IMF", temp, out)) return false;
    std::optional<serialization::BufferedFileReader> reader;
    if (in) reader.emplace(in, buffers.reading(), buffers.size());
    serialization::BufferedFileWriter writer(out, buffers.writing(), buffers.size());
    // The number of records is known at the end.
    ok = writer.writePod(VERSION) && writer.writePod(static_cast<uint16_t>(0));
    uint16_t left = storedCount_;
    uint16_t next = 0;
    Record stored;
    const auto readStored = [&] { ok = ok && reader->read(&stored, kRecordBytes); };
    if (left > 0) readStored();
    while (ok && (left > 0 || next < addedCount_)) {
      const bool takeAdded = next < addedCount_ && (left == 0 || keyOf(added_[next]) <= keyOf(stored));
      // One that is in both was read anew after the card had failed to give it: the later one stands.
      const bool passStored = !takeAdded || (left > 0 && keyOf(added_[next]) == keyOf(stored));
      ok = writer.write(takeAdded ? &added_[next] : &stored, kRecordBytes);
      ++count;
      if (takeAdded) ++next;
      if (passStored && --left > 0) readStored();
    }
    const auto total = static_cast<uint16_t>(count);
    ok = ok && count <= UINT16_MAX && writer.flush() && out.seek(sizeof(VERSION)) &&
         out.write(&total, sizeof(total)) == sizeof(total);
    writer.discard();
    ok = out.close() && ok;
  }
  if (!ok || !FileReplace::replaceOwn(temp.c_str(), path.c_str())) {
    LOG_ERR("IMF", "images.bin could not be written with %u more", static_cast<unsigned>(addedCount_));
    Storage.remove(temp.c_str());
    return false;
  }
  storedCount_ = static_cast<uint16_t>(count);
  addedCount_ = 0;
  LOG_DBG("IMF", "Persisted image manifest: %u entries", static_cast<unsigned>(storedCount_));
  return true;
}

bool EpubImageManifest::openResolveZip(const std::string& epubPath) {
  // Reuse a single ZipFile across misses: it caches the EOCD details and a sequential
  // central-directory cursor in its members, so consecutive image lookups resume the scan
  // instead of re-reading the whole central directory each time. A fresh ZipFile per call made
  // this O(images × entries) of SD I/O, and because it all runs inside one parser write() —
  // which the section build's time budget cannot interrupt mid-call — an image-heavy section
  // froze input for the duration of the (background) build.
  if (!resolveZip_ || resolveEpubPath_ != epubPath) {
    resolveEpubPath_ = epubPath;
    resolveZip_.reset(new (std::nothrow) ZipFile(resolveEpubPath_));
    if (!resolveZip_) {
      LOG_ERR("IMF", "resolve: ZipFile alloc failed");
      return false;
    }
  }
  // Open once and keep it open across all the resolves in this build. ZipFile::close() wipes
  // the cursor — so closing per image would re-scan the central directory from the start every
  // time, which is most of the per-image cost on a large book. persistIfDirty() (run once at
  // each build's end, under RenderLock) releases the handle. While open, loadFileStatSlim and
  // readBytesFromStat also share this one SD open instead of opening/closing per call.
  if (!resolveZip_->isOpen() && !resolveZip_->open()) {
    LOG_DBG("IMF", "resolve: failed to open zip %s", epubPath.c_str());
    return false;
  }
  return true;
}

EpubImageManifest::Resolve EpubImageManifest::resolve(const std::string& epubPath, const std::string& epubEntryPath,
                                                      ImageDimensions& out, BuildArena* scratch) {
  const uint64_t key = keyFor(epubEntryPath);
  if (const auto r = findRecord(key)) {
    out.width = r->width;
    out.height = r->height;
    return Resolve::Resolved;
  }

  // Miss: read just this one image's header by its central-dir offset. One image, on demand —
  // not the whole book. An EPUB that cannot be opened, or a card that has just failed, is a matter of the moment, not
  // a verdict on the image: with nothing in the queue for it, the chapter is laid out again later.
  if (!openResolveZip(epubPath)) return Resolve::Deferred;
  ZipFile& zf = *resolveZip_;

  ZipFile::FileStatSlim stat = {};
  if (const ZipFile::Lookup listed = zf.lookUp(epubEntryPath.c_str(), &stat); listed != ZipFile::Lookup::Found) {
    LOG_DBG("IMF", "resolve: entry not found: %s", epubEntryPath.c_str());
    return listed == ZipFile::Lookup::NotThere ? Resolve::Unreadable : Resolve::Deferred;
  }

  // Probe-window read: kHeaderBufSize (the ~8 KB task stack cannot hold it) for the duration of
  // this call only, plus the bounded ring readBytesFromStat sizes to the same amount. From the
  // build's arena when one is lent: measured on the X3 (run 19), these 8.7 KB, taken and released
  // inside one SAX chunk, were the section build's heap trough (12 864 free against 22 036 at the
  // page boundaries around it), while ~37 KB of the arena sat idle -- a probe never overlaps an
  // image walk, which is what fills the arena. A block of its own, released before returning.
  BuildArena::Block probeBlock;
  uint8_t* headerBuf = nullptr;
  if (scratch != nullptr && scratch->valid()) {
    probeBlock = scratch->reserveBlock();
    headerBuf = static_cast<uint8_t*>(scratch->alloc(kHeaderBufSize));
    if (headerBuf == nullptr) scratch->release(probeBlock);
  }
  const bool headerInArena = headerBuf != nullptr;
  if (!headerInArena) headerBuf = static_cast<uint8_t*>(malloc(kHeaderBufSize));
  if (!headerBuf) {
    LOG_ERR("IMF", "resolve: header buffer alloc failed (%u bytes)", static_cast<unsigned>(kHeaderBufSize));
    // A moment's heap, not a verdict on the image: same treatment as a header that outruns the
    // window, so the build's end (or a later build) gets to answer it.
    return deferFor(key, stat);
  }
  const size_t bytesRead = zf.readBytesFromStat(stat, headerBuf, kHeaderBufSize, headerInArena ? scratch : nullptr);
  ImageDimensions dims = {0, 0};
  bool needMore = false;
  const bool ok = bytesRead > 0 && parseImageDimensions(headerBuf, bytesRead, dims, &needMore);
  if (headerInArena) {
    scratch->release(probeBlock);
  } else {
    free(headerBuf);
  }
  headerBuf = nullptr;

  if (ok && dims.width > 0 && dims.height > 0) {
    insertEntry(key, dims, scratch);
    LOG_DBG("IMF", "Resolved %s -> %dx%d (%u cached)", epubEntryPath.c_str(), dims.width, dims.height,
            static_cast<unsigned>(entryCount()));
    out = dims;
    return Resolve::Resolved;
  }
  // The whole entry fitted in the window and still showed no SOF: a truncated file, which no
  // walk can do better on. Only a header that really continues past the window is deferred.
  if (needMore && bytesRead >= stat.uncompressedSize) needMore = false;
  if (needMore || bytesRead == 0) {
    // needMore: a valid JPEG whose SOF lies beyond the window (Exif/IPTC/XMP/ICC ahead of it —
    // 10-29 KB per image in the books this was measured on). bytesRead == 0: the bounded read
    // itself found no room or no bytes. Neither says anything about the image; both are answered
    // by the streaming walk (resolveDeferredNow mid-parse, resolvePending at a build's end).
    LOG_DBG("IMF", "resolve: header beyond %u B window, deferred: %s", static_cast<unsigned>(kHeaderBufSize),
            epubEntryPath.c_str());
    return deferFor(key, stat);
  }
  LOG_DBG("IMF", "resolve: no dimensions for %s", epubEntryPath.c_str());
  return Resolve::Unreadable;
}

EpubImageManifest::Resolve EpubImageManifest::deferFor(const uint64_t key, const ZipFile::FileStatSlim& stat) {
  // Where the card does not say whether it is there, it is not put there a second time: a later build asks again.
  if (findPending(key, nullptr) != HalStorage::Found::No) return Resolve::Deferred;
  // Append to the queue on the card: no per-image memory, no cap, and it outlives the session.
  FsFile f;
  const std::string path = pendingPath();
  // Made anew only where there is none for certain: a card error must not empty the queue.
  const bool opened = Storage.lookUp(path.c_str()) == HalStorage::Found::No ? Storage.openFileForWrite("IMF", path, f)
                                                                            : Storage.openFileForUpdate("IMF", path, f);
  // Behind the last whole record: one that a full card cut short would shift all that follow.
  bool queued = opened && f.seek(f.size() / kPendingRecordBytes * kPendingRecordBytes) && writePending(f, key, stat);
  if (opened) queued = f.close() && queued;
  if (queued) {
    ++pendingLive_;
  } else {
    LOG_ERR("IMF", "defer: cannot write %s; image stays unqueued for this build", path.c_str());
  }
  return Resolve::Deferred;  // for the caller in any case; the next build's miss retries one that is not queued
}

HalStorage::Found EpubImageManifest::findPending(const uint64_t key, ZipFile::FileStatSlim* stat) const {
  if (pendingLive_ == 0) return HalStorage::Found::No;
  const std::string path = pendingPath();
  FsFile f;
  if (!Storage.openFileForRead("IMF", path, f)) {
    return Storage.lookUp(path.c_str()) == HalStorage::Found::No ? HalStorage::Found::No : HalStorage::Found::Unknown;
  }
  uint64_t k = 0;
  ZipFile::FileStatSlim s = {};
  HalStorage::Found next = HalStorage::Found::No;
  do {
    next = readPending(f, k, s);
  } while (next == HalStorage::Found::Yes && k != key);
  f.close();
  if (next == HalStorage::Found::Yes && stat) *stat = s;
  return next;
}

size_t EpubImageManifest::walkBytesFor(const ZipFile::FileStatSlim& stat, const size_t outputCap) {
  // EntryReader::open(stat, cap): the read chunk, plus — for a deflated entry — a ring sized to
  // what will be read. A stored entry needs no ring; its walk is a seek.
  constexpr uint16_t kZipMethodStored = 0;
  const size_t expected = outputCap == 0 ? stat.uncompressedSize : std::min<size_t>(stat.uncompressedSize, outputCap);
  const size_t ring = stat.method == kZipMethodStored ? 0 : InflateReader::ringSizeFor(expected);
  return kWalkChunkBytes + ring;
}

size_t EpubImageManifest::deferredWalkBytes(const std::string& epubEntryPath) const {
  ZipFile::FileStatSlim stat = {};
  return findPending(keyFor(epubEntryPath), &stat) == HalStorage::Found::Yes ? walkBytesFor(stat, kWalkStageBytes) : 0;
}

EpubImageManifest::Walk EpubImageManifest::walkEntry(const ZipFile::FileStatSlim& stat, ImageDimensions& dims,
                                                     BuildArena* arena, const size_t heapBudget) {
  if (!resolveZip_ || (!resolveZip_->isOpen() && !resolveZip_->open())) return Walk::NeedsHeap;
  // Stage caps: the leading kWalkStageBytes, then the whole entry. The second stage is only
  // reached when the first ended with the marker chain still consistent (needMore), and is
  // skipped when the first already covered the entry.
  const size_t caps[2] = {kWalkStageBytes, 0};
  for (const size_t cap : caps) {
    if (cap != 0 && cap >= stat.uncompressedSize) {
      // The stage would read the whole entry: identical to the final stage, so run that one.
      continue;
    }
    const size_t need = walkBytesFor(stat, cap);
    // Prefer the caller's arena: the borrowed secondary framebuffer, idle once its build is
    // finished, is the only region of full-ring size a C3 reader session ever has. EntryReader
    // reserves a block and releases it on close, so the arena is left as found. Without an arena
    // (or one too small) the heap must cover it, within the caller's budget.
    BuildArena* stageArena = nullptr;
    if (arena && arena->valid() && arena->capacity() - arena->used() >= need + 2 * alignof(std::max_align_t)) {
      stageArena = arena;
    }
    if (!stageArena && heapBudget != 0 && need > heapBudget) {
      LOG_DBG("IMF", "walk stage %u: needs %u contiguous, budget %u", static_cast<unsigned>(cap),
              static_cast<unsigned>(need), static_cast<unsigned>(heapBudget));
      return Walk::NeedsHeap;
    }
    // Its own file handle, so the resolve zip's central-directory cursor is untouched.
    // EntryReader::open allocates nothrow, logs the exact shortfall and returns false.
    ZipFile::EntryReader reader(*resolveZip_, kWalkChunkBytes, stageArena);
    if (!reader.open(stat, cap)) return Walk::NeedsHeap;
    bool needMore = false;
    if (JpegToFramebufferConverter::getDimensionsFromEntryReader(reader, dims, nullptr, &needMore) && dims.width > 0 &&
        dims.height > 0) {
      return Walk::Resolved;
    }
    if (!needMore || cap == 0) return Walk::Unreadable;
  }
  return Walk::Unreadable;
}

EpubImageManifest::Walk EpubImageManifest::resolveDeferredNow(const std::string& epubPath,
                                                              const std::string& epubEntryPath, ImageDimensions& out,
                                                              const size_t heapBudget, BuildArena* arena) {
  const uint64_t key = keyFor(epubEntryPath);
  ZipFile::FileStatSlim stat = {};
  const HalStorage::Found queued = findPending(key, &stat);
  if (queued == HalStorage::Found::No) return Walk::Unreadable;
  if (queued == HalStorage::Found::Unknown || !openResolveZip(epubPath)) return Walk::NeedsHeap;
  ImageDimensions dims = {0, 0};
  const Walk walk = walkEntry(stat, dims, arena, heapBudget);
  if (walk != Walk::Resolved) return walk;
  const bool remembered = insertEntry(key, dims, arena);
  LOG_DBG("IMF", "Resolved %s -> %dx%d by walk (%u cached)", epubEntryPath.c_str(), dims.width, dims.height,
          static_cast<unsigned>(entryCount()));
  out = dims;
  // Its record stays in images.pending as a dead entry until the next compaction. One not remembered is still live.
  if (remembered && pendingLive_ > 0) --pendingLive_;
  return Walk::Resolved;
}

size_t EpubImageManifest::resolvePending(BuildArena* walkArena, const std::string& epubPath) {
  const std::string path = pendingPath();
  if (Storage.lookUp(path.c_str()) == HalStorage::Found::No) {
    pendingLive_ = 0;
    return 0;
  }
  const std::string& bookPath = epubPath.empty() ? resolveEpubPath_ : epubPath;
  if (bookPath.empty() || !openResolveZip(bookPath)) {
    LOG_ERR("IMF", "resolvePending: no book to walk %u queued image(s) in", static_cast<unsigned>(pendingLive_));
    return 0;
  }
  FsFile in;
  if (!Storage.openFileForRead("IMF", path, in)) return 0;
  // Walks short of memory are kept -- written to a temp file as we go, so the working set is one
  // record whatever the queue's length -- which then replaces the queue.
  const std::string tempPath = cachePath_ + kPendingTempFile;
  FsFile keep;
  const bool keeping = Storage.openFileForWrite("IMF", tempPath, keep);
  bool allKept = keeping;
  size_t resolved = 0;
  uint16_t kept = 0;
  uint64_t key = 0;
  ZipFile::FileStatSlim stat = {};
  const auto keepQueued = [&] {
    allKept = allKept && writePending(keep, key, stat);
    ++kept;
  };
  HalStorage::Found next = HalStorage::Found::No;
  while ((next = readPending(in, key, stat)) == HalStorage::Found::Yes) {
    if (findRecord(key)) continue;  // resolved inline earlier: dead record
    // Not walked where its dimensions could not be kept.
    if (!makeRoom(walkArena)) {
      keepQueued();
      continue;
    }
    // Largest-free-block readings land a few bytes under the round number (allocator
    // bookkeeping), so the heap budget sits just under what the allocator reports.
    const uint32_t maxAlloc = ESP.getMaxAllocHeap();
    const size_t heapBudget = maxAlloc > kWalkHeapSlack ? maxAlloc - kWalkHeapSlack : 1;
    ImageDimensions dims = {0, 0};
    switch (walkEntry(stat, dims, walkArena, heapBudget)) {
      case Walk::Resolved:
        // One that could not be kept is not resolved: its chapter would be laid out again and not find it.
        if (insertEntry(key, dims, walkArena)) {
          ++resolved;
        } else {
          keepQueued();
        }
        break;
      case Walk::NeedsHeap:
        LOG_DBG("IMF", "resolvePending: no room for a walk (have %u contiguous); still pending",
                static_cast<unsigned>(maxAlloc));
        // An image only memory stood in the way of stays queued: the reader retries it from the
        // borrowed framebuffer (the one region of full-ring size it can always get), so a walk is
        // never quietly dropped between builds.
        keepQueued();
        break;
      case Walk::Unreadable:
        // Dropped; the next build's miss re-probes it and decides again.
        LOG_DBG("IMF", "resolvePending: no dimensions for a queued image");
        break;
    }
  }
  in.close();
  if (keeping) allKept = keep.close() && allKept;

  // What was kept is then not all there is, and the queue stays as it was for the next walk. A place that fails that
  // one too is given up, with the images behind it: each is queued anew when its chapter is laid out the next time,
  // which a queue nobody can read would refuse for good.
  pendingCardError_ = next == HalStorage::Found::Unknown && !pendingCardError_;
  if (pendingCardError_) {
    if (keeping) Storage.remove(tempPath.c_str());
    pendingLive_ -= static_cast<uint16_t>(std::min<size_t>(resolved, pendingLive_));
    return resolved;
  }
  pendingLive_ = kept;

  // Compact: the queue becomes exactly the kept records. A resolved image leaves it only once its dimensions are in
  // images.bin, for until then they are in memory alone. The merge is the one persistIfDirty() would do right after.
  if (mergeRefused_ || !mergeAdded(walkArena) || !allKept ||
      (kept > 0 && !FileReplace::replaceOwn(tempPath.c_str(), path.c_str()))) {
    // The card took no whole copy: leave the queue as it was (dead and unresolved records both stay,
    // and the count excludes the dead ones).
    LOG_ERR("IMF", "resolvePending: cannot rewrite %s; queue left uncompacted", path.c_str());
    if (keeping) Storage.remove(tempPath.c_str());
    return resolved;
  }
  if (kept == 0) {
    Storage.remove(path.c_str());
    Storage.remove(tempPath.c_str());
  }
  return resolved;
}

void EpubImageManifest::closeHandles() {
  if (stored_) stored_.close();
  // Release the SD descriptor the resolve loop held open across this build's images. The
  // ZipFile object itself is kept (cheap) and reused for the next build, which reopens lazily.
  if (resolveZip_) resolveZip_->close();
}

void EpubImageManifest::persistIfDirty(BuildArena* const scratch) {
  // The build whose resolves just ran is finished — release the handle they kept open.
  closeHandles();
  recent_.reset();
  recentCount_ = 0;
  recentNext_ = 0;
  mergeRefused_ = false;
  if (!mergeAdded(scratch)) return;  // what it could not write waits for the next build's end
  added_.reset();
  addedRoom_ = 0;
}

void EpubImageManifest::releaseMemory() {
  persistIfDirty();
  added_.reset();
  addedRoom_ = 0;
  addedCount_ = 0;
  storedCount_ = 0;
  resolveZip_.reset();
  std::string().swap(resolveEpubPath_);
  loaded_ = false;
}
