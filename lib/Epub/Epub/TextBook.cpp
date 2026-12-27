#include "TextBook.h"

#include <BufferedFileIO.h>
#include <FsHelpers.h>
#include <HalStorage.h>
#include <HalSystem.h>
#include <HtmlOut.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>

using txt_source::hrefOf;
using txt_source::parseHref;
using txt_source::Range;

namespace {

constexpr char kTitlesFile[] = "/toc.txt.tmp";
constexpr size_t kReadBytes = 4096;
// What index() records beside book.bin, in the file an EPUB keeps its fingerprint in: this, the fingerprint, the format
// byte.
constexpr char kRecordFile[] = "/fingerprint.bin";
constexpr uint32_t kRecordMagic = 0x31465854;  // "TXF1"
constexpr size_t kRecordBytes = 4 + 8 + 1;
// The scan stops here in a file of another encoding, which is refused each time it is opened.
constexpr uint32_t kSampleBytes = 64 * 1024;
static_assert(kSampleBytes % kReadBytes == 0, "the scan is asked at the end of a read");
// Set for the heap of the C3 boards when BookMetadataCache::buildBookBin() held an entry per spine item: a first open
// of 12,000 took 40 KB at its peak in a host test. What it holds is the same for a book of any length now, but no
// longer one has been tried on a reader. The text after the last one belongs to it.
constexpr uint32_t kMaxSpines = 8000;

// The scan's spines on their way to book.bin: the spine records at once, the headings into a file, as the TOC is
// written after the last spine (BookMetadataCache).
class IndexSink final : public TextScanSink {
 public:
  IndexSink(const TextFormat& format, BookMetadataCache& cache, serialization::BufferedFileWriter& titles)
      : format_(format), cache_(cache), titles_(titles) {}

  bool onHeading(const TextHeading& heading) override {
    if (full()) return true;  // its spine is not one of the book's
    ranks_[heading.rank] = true;
    title_.assign(heading.title);
    titles_.writePod(heading.offset);
    titles_.writePod(heading.rank);
    titles_.writeString(title_);
    headings_++;
    return true;
  }

  bool onSpine(const TextSpine& spine) override {
    // The rest of the text goes to the last one.
    if (full()) {
      last_.end = spine.end;
      return true;
    }
    flush();
    last_ = spine;
    pending_ = true;
    return true;
  }

  void flush() {
    if (!pending_) return;
    cache_.createSpineEntry(hrefOf(format_.hrefFolder, last_));
    if (spines_ == 0) first_ = last_;
    spines_++;
    pending_ = false;
  }

  [[nodiscard]] uint32_t spines() const { return spines_; }
  [[nodiscard]] uint32_t headings() const { return headings_; }
  [[nodiscard]] const Range& first() const { return first_; }
  // How deep in the TOC: the widest rank the book has is 1.
  [[nodiscard]] uint8_t depthOf(const uint8_t rank) const {
    return static_cast<uint8_t>(std::count(ranks_.begin(), ranks_.begin() + rank + 1, true));
  }

 private:
  [[nodiscard]] bool full() const { return spines_ + (pending_ ? 1 : 0) >= kMaxSpines; }

  const TextFormat& format_;
  BookMetadataCache& cache_;
  serialization::BufferedFileWriter& titles_;
  std::string title_;  // keeps its capacity from one heading to the next
  Range last_;
  Range first_;
  bool pending_ = false;
  uint32_t spines_ = 0;
  uint32_t headings_ = 0;
  std::array<bool, kTextRanks> ranks_{};
};

// Feeds the scan up to `bytes` of the file, from where it stands. False on a read error, or when `onChunk`, which is
// given the bytes read so far, returns false.
template <typename OnChunk>
bool feedScan(FsFile& file, TextScan& scan, uint8_t* buffer, const uint32_t bytes, OnChunk&& onChunk) {
  for (uint32_t done = 0; done < bytes;) {
    const size_t want = std::min<size_t>(kReadBytes, bytes - done);
    const int got = file.read(buffer, want);
    if (got <= 0) {
      LOG_ERR("TXS", "Reading the text failed at %u of %u", static_cast<unsigned>(done), static_cast<unsigned>(bytes));
      return false;
    }
    if (!scan.feed(buffer, static_cast<size_t>(got))) return false;
    done += static_cast<uint32_t>(got);
    HalSystem::feedWatchdog();
    if (!onChunk(done)) return false;
  }
  return true;
}

// The TOC, from the headings the sink kept. Both they and the spine items are in the order of the text, so the item
// each heading is in is found by reading the items on.
bool writeToc(const TextFormat& format, const std::string& titlesPath, BookMetadataCache& cache, const IndexSink& sink,
              const std::string& bookTitle, BuildArena* scratch) {
  if (!cache.beginTocPass(scratch)) return false;
  if (sink.headings() == 0) {
    // A book with no headings has one chapter, the book: an empty TOC would leave nothing to step through.
    cache.createTocEntry(bookTitle, hrefOf(format.hrefFolder, sink.first()), "", 1);
    return cache.endTocPass();
  }
  FsFile titles;
  if (!Storage.openFileForRead("TXS", titlesPath, titles)) {
    cache.endTocPass();
    return false;
  }
  bool ok = true;
  {
    serialization::BufferedFileReader in(titles);
    std::string title;
    std::string href;
    Range range;
    for (uint32_t i = 0; i < sink.headings() && ok; ++i) {
      uint32_t offset = 0;
      uint8_t rank = 0;
      ok = in.readPod(offset) && in.readPod(rank) && rank < kTextRanks && in.readString(title);
      while (ok && range.end <= offset) ok = cache.nextSpineHref(href) && parseHref(href, range);
      if (!ok) break;
      char anchor[12] = "";
      if (format.headingsShareItems && offset != range.begin) {
        snprintf(anchor, sizeof(anchor), "h%lu", static_cast<unsigned long>(offset));
      }
      cache.createTocEntry(title, href, anchor, sink.depthOf(rank));
    }
  }
  titles.close();
  if (!ok) LOG_ERR("TXS", "The headings did not read back");
  return cache.endTocPass() && ok;
}

// Tried twice: a book whose record is not to be had is scanned and all its chapters are laid out anew, too much for one
// read the card did not answer.
bool readRecord(const std::string& path, uint8_t (&record)[kRecordBytes]) {
  for (int tries = 0; tries < 2; ++tries) {
    // A plain open: openFileForRead logs the miss of a first open.
    FsFile file = Storage.open(path.c_str());
    if (file && file.read(record, sizeof(record)) == static_cast<int>(sizeof(record))) return true;
  }
  return false;
}

}  // namespace

// Tells another file on the same path from the one the cache was built from: size, modify stamp and the format's
// version.
bool TextBook::fingerprint(uint64_t* out) const {
  FsFile file;
  if (!Storage.openFileForRead("TXS", path_, file)) return false;
  uint16_t date = 0;
  uint16_t time = 0;
  if (!file.getModifyDateTime(&date, &time)) date = time = 0;
  const uint32_t facts[] = {static_cast<uint32_t>(file.size()), (uint32_t{date} << 16) | time, format_.version};
  file.close();
  *out = HashUtils::fnvHash64(reinterpret_cast<const char*>(facts), sizeof(facts));
  return true;
}

bool TextBook::cacheIsCurrent() {
  uint8_t record[kRecordBytes];
  if (!readRecord(cachePath_ + kRecordFile, record)) return false;
  uint32_t magic = 0;
  uint64_t recorded = 0;
  uint64_t now = 0;
  memcpy(&magic, record, sizeof(magic));
  memcpy(&recorded, record + 4, sizeof(recorded));
  if (magic != kRecordMagic) return false;
  // A file that cannot be read now says nothing against its cache.
  if (fingerprint(&now) && now != recorded) return false;
  formatByte_ = record[12];
  return true;
}

bool TextBook::writeRecord() const {
  uint64_t now = 0;
  if (!fingerprint(&now)) return false;
  uint8_t record[kRecordBytes];
  memcpy(record, &kRecordMagic, 4);
  memcpy(record + 4, &now, 8);
  record[12] = formatByte_;
  FsFile file;
  if (Storage.openFileForWrite("TXS", cachePath_ + kRecordFile, file) &&
      file.write(record, sizeof(record)) == sizeof(record) && file.close()) {
    return true;
  }
  LOG_ERR("TXS", "Could not write the record of %s", path_.c_str());
  return false;
}

bool TextBook::index(BookMetadataCache& cache, BuildArena* scratch, void (*progress)(void* ctx, uint8_t percent),
                     void* progressCtx) {
  const uint32_t start = millis();
  BookMetadataCache::BookMetadata metadata;
  if (!cache.beginWrite()) return false;
  const Scanned scanned = scan(cache, metadata, scratch, progress, progressCtx);
  // The record goes before book.bin, which without it would be taken for another file's at the next open.
  const bool built = scanned == Scanned::Ok && cache.endWrite() && writeRecord() &&
                     cache.buildBookBin(path_, metadata, scratch, format_.format);
  cache.cleanupTmpFiles();
  refused_ = scanned == Scanned::NotUtf8;
  if (refused_) {
    LOG_INF("TXS", "Not UTF-8: %s", path_.c_str());
  } else if (!built) {
    LOG_ERR("TXS", "Could not index the text");
  } else {
    LOG_INF("TXS", "Indexed in %lu ms", static_cast<unsigned long>(millis() - start));
  }
  return built;
}

std::string TextBook::titleOf(const std::string& path) {
  std::string name = path.substr(path.rfind('/') + 1);
  if (FsHelpers::hasTextBookExtension(name)) name.resize(name.rfind('.'));
  return name;
}

bool TextBook::isNotUtf8(const TextScanResult& counted) {
  // Measured 2026-12-23, bad sequences to bytes: GBK, Big5, Shift-JIS, EUC-JP, cp949 and cp1251 text 52% to 84%,
  // UTF-16 Chinese with no BOM 29%, which has 2.6% NUL bytes too. Dense French in cp1252 has 20%, and is worth opening:
  // only its accents are lost.
  const uint32_t bytes = counted.textBytes;  // not what pads a broken download: it would let all of these pass
  return counted.utf16Bom || uint64_t{counted.nulBytes} * 100 > bytes || uint64_t{counted.badSequences} * 4 > bytes;
}

TextBook::Scanned TextBook::scan(BookMetadataCache& cache, BookMetadataCache::BookMetadata& metadata,
                                 BuildArena* scratch, void (*progress)(void* ctx, uint8_t percent), void* progressCtx) {
  const auto buffer = makeUniqueNoThrow<uint8_t[]>(kReadBytes);
  FsFile file;
  if (!buffer || !Storage.openFileForRead("TXS", path_, file)) {
    LOG_ERR("TXS", "Cannot read %s", path_.c_str());
    return Scanned::Failed;
  }
  const uint32_t size = static_cast<uint32_t>(file.size());

  const std::string titlesPath = cachePath_ + kTitlesFile;
  FsFile titles;
  if (!cache.beginContentOpfPass()) return Scanned::Failed;
  if (!Storage.openFileForWrite("TXS", titlesPath, titles)) {
    cache.endContentOpfPass();
    return Scanned::Failed;
  }
  bool ok = false;
  bool notUtf8 = false;
  TextScanResult found;
  serialization::BufferedFileWriter titlesOut(titles);
  IndexSink sink(format_, cache, titlesOut);
  if (const auto pass = format_.makeScan(sink)) {
    ok = feedScan(file, *pass, buffer.get(), size, [&](const uint32_t done) {
      // The BOM of UTF-16 is known only after finish(), but such a text has the NULs or the bad sequences too.
      if (done == kSampleBytes && isNotUtf8(pass->result())) {
        notUtf8 = true;
        return false;
      }
      if (progress != nullptr) progress(progressCtx, static_cast<uint8_t>(uint64_t{done} * 90 / size));
      return true;
    });
    ok = ok && pass->finish();
    if (ok) found = pass->result();
  } else {
    LOG_ERR("TXS", "OOM: the scan");
  }
  file.close();
  if (ok && found.spines == 0) sink.onSpine({0, size, 0});  // an empty file is an empty chapter
  sink.flush();
  ok = titlesOut.flush() && ok;
  ok = titles.close() && ok;
  ok = cache.endContentOpfPass() && ok;

  if (notUtf8 || (ok && isNotUtf8(found))) {
    Storage.remove(titlesPath.c_str());
    return Scanned::NotUtf8;
  }
  metadata.title = titleOf(path_);
  metadata.language = found.language;
  formatByte_ = found.formatByte;
  ok = ok && writeToc(format_, titlesPath, cache, sink, metadata.title, scratch);
  Storage.remove(titlesPath.c_str());
  LOG_INF("TXS", "%u spines, %u headings, format byte %u, language %s", static_cast<unsigned>(sink.spines()),
          static_cast<unsigned>(sink.headings()), formatByte_, found.language);
  return ok ? Scanned::Ok : Scanned::Failed;
}

bool TextBook::SpineWriter::begin(const TextBook& book, const Range& range, Print& out) {
  if (!Storage.openFileForRead("TXS", book.path_, file_) || !file_.seek(range.begin)) {
    LOG_ERR("TXS", "Cannot read %s at %u", book.path_.c_str(), static_cast<unsigned>(range.begin));
    return false;
  }
  writer_ = book.format_.makeWriter(range, book.formatByte_, out);
  if (!writer_) {
    LOG_ERR("TXS", "OOM: the HTML writer");
    return false;
  }
  bytes_ = left_ = range.end - range.begin;
  return true;
}

bool TextBook::SpineWriter::step(uint8_t* buffer, const size_t size, bool* done) {
  if (left_ > 0) {
    const int got = file_.read(buffer, std::min<size_t>(size, left_));
    if (got <= 0) {
      LOG_ERR("TXS", "Reading the text failed, %u bytes left", static_cast<unsigned>(left_));
      return false;
    }
    left_ -= static_cast<uint32_t>(got);
    if (!writer_->feed(buffer, static_cast<size_t>(got))) return false;
  }
  *done = left_ == 0;
  return !*done || writer_->finish();
}

bool TextBook::itemSize(const std::string& href, size_t* size) {
  Range range;
  if (!parseHref(href, range)) return false;
  *size = range.end - range.begin;
  return true;
}

bool TextBook::writeItem(const std::string& href, Print& out, const bool* stop, const size_t textCap) const {
  Range range;
  if (!parseHref(href, range)) return false;
  if (textCap != 0 && textCap < range.end - range.begin) range.end = range.begin + static_cast<uint32_t>(textCap);
  const auto buffer = makeUniqueNoThrow<uint8_t[]>(kReadBytes);
  SpineWriter writer;
  if (!buffer || !writer.begin(*this, range, out)) return false;
  for (bool done = false; !done;) {
    const bool ok = writer.step(buffer.get(), kReadBytes, &done);
    if (stop != nullptr && *stop) return true;
    if (!ok) return false;
  }
  return true;
}

bool TextBook::visibleBytes(const Range& range, uint32_t* out) const {
  class Nowhere final : public Print {
   public:
    size_t write(uint8_t) override { return 1; }
    size_t write(const uint8_t*, const size_t size) override { return size; }
  };
  Nowhere nowhere;
  const auto buffer = makeUniqueNoThrow<uint8_t[]>(kReadBytes);
  SpineWriter writer;
  if (!buffer || !writer.begin(*this, range, nowhere)) return false;
  for (bool done = false; !done;) {
    if (!writer.step(buffer.get(), kReadBytes, &done)) return false;
    HalSystem::feedWatchdog();
  }
  *out = writer.visibleBytes();
  return true;
}

uint32_t TextBook::fileSize() const {
  FsFile file;
  return Storage.openFileForRead("TXS", path_, file) ? static_cast<uint32_t>(file.size()) : 0;
}

bool TextBook::isWholeDocument(FsFile& file) {
  char end[kTextHtmlEnd.size()];
  const size_t size = file.size();
  const bool whole = size > sizeof(end) && file.seek(size - sizeof(end)) &&
                     file.read(end, sizeof(end)) == static_cast<int>(sizeof(end)) &&
                     std::string_view(end, sizeof(end)) == kTextHtmlEnd;
  return file.seek(0) && whole;
}
