#include "SerialTransferDevice.h"

#include <Arduino.h>
#include <FileReplace.h>
#include <FileRespell.h>
#include <FolderWalk.h>
#include <FsHelpers.h>
#include <HalSystem.h>  // feedWatchdog()
#include <Logging.h>

#include <cstdarg>
#include <ctime>

#include "BookCacheReset.h"
#include "BookRelocation.h"
#include "RecentBooksStore.h"

namespace {

// Convert a FAT modify date/time (as returned by HalFile::getModifyDateTime) to
// unix seconds for the 'A' listing's mtime field. Returns 0 if unavailable.
uint32_t fatToUnix(uint16_t fdate, uint16_t ftime) {
  if (fdate == 0) return 0;
  struct tm t = {};
  t.tm_year = ((fdate >> 9) & 0x7F) + 80;  // FAT year is since 1980; tm_year since 1900
  t.tm_mon = ((fdate >> 5) & 0x0F) - 1;
  t.tm_mday = fdate & 0x1F;
  t.tm_hour = (ftime >> 11) & 0x1F;
  t.tm_min = (ftime >> 5) & 0x3F;
  t.tm_sec = (ftime & 0x1F) * 2;
  t.tm_isdst = -1;
  const time_t e = mktime(&t);
  return e < 0 ? 0 : static_cast<uint32_t>(e);
}
// Per-byte read timeout while a transfer message is in flight. Must stay small
// so a stalled host can't freeze loop() (and with it button/cancel handling)
// for long.
constexpr unsigned long kReadTimeoutMs = 2000;

// Give up a stalled TX (download) only after the host has made no progress for
// this long, so a vanished host can't hang the transfer forever.
constexpr unsigned long kWriteStallAbortMs = 15000;

// Last path component (handles both '/' and '\\' separators the host may send).
std::string baseName(const std::string& path) {
  const size_t slash = path.find_last_of("/\\");
  return slash == std::string::npos ? path : path.substr(slash + 1);
}

// Where uploaded books land. MicroReader scans the whole card recursively, so
// the exact folder is cosmetic; a dedicated folder keeps uploads tidy.
constexpr char kBooksRoot[] = "/books";

// An upload is written to <path>.part and takes the place of <path> only once it is complete and
// its CRC checks out, so a transfer that fails leaves the book it would replace as it was. Opening
// <path> for writing truncated that book at once, and the failure path then removed it.
std::string uploadPartPath(const std::string& path) { return path + ".part"; }

// `path` as the reader spells it, which is what it names a book's cache folder after.
std::string cardPath(const std::string& path) { return "/" + FsHelpers::normalisePath(path); }

// How long the host hears nothing while no book is found. MicroReader's Calibre plugin gives up after 5 s.
constexpr unsigned long kListQuietMs = 2000;
}  // namespace

SerialTransferDevice::SerialTransferDevice() : protocol_(*this) {}

bool SerialTransferDevice::poll() {
  hostGone_ = false;
  return protocol_.poll();
}

void SerialTransferDevice::dropByte() {
  if (!lookahead_.empty()) {
    lookahead_.pop_front();
    return;
  }
  if (logSerial.available() > 0) logSerial.read();
}

void SerialTransferDevice::tidy() {
  if (tidyDue_) tidyDue_ = BookCache::sweepSetAside("/.crosspoint", kTidySliceMs) == BookCache::Sweep::More;
}

void SerialTransferDevice::emitStatus(const char* fmt, ...) {
  if (!statusFn_) return;
  char buf[96];
  va_list args;
  va_start(args, fmt);
  vsnprintf(buf, sizeof(buf), fmt, args);
  va_end(args);
  statusFn_(statusCtx_, buf);
}

size_t SerialTransferDevice::available() {
  const int live = logSerial.available();
  return lookahead_.size() + (live > 0 ? static_cast<size_t>(live) : 0);
}

int SerialTransferDevice::peek(size_t i) {
  // Pull bytes into the lookahead until it holds index i (non-destructive read).
  while (lookahead_.size() <= i) {
    const int b = logSerial.read();
    if (b < 0) return -1;  // nothing more available right now
    lookahead_.push_back(static_cast<uint8_t>(b));
  }
  return lookahead_[i];
}

int SerialTransferDevice::readByte() {
  if (!lookahead_.empty()) {
    const int b = lookahead_.front();
    lookahead_.pop_front();
    return b;
  }
  const unsigned long start = millis();
  while (logSerial.available() <= 0) {
    if (millis() - start >= kReadTimeoutMs) return -1;
    // Yield + feed the watchdog while waiting so a slow/stalled host can't trip
    // the task WDT or peg the CPU (the old busy-wait did both).
    HalSystem::feedWatchdog();
    vTaskDelay(1);
  }
  return logSerial.read();
}

void SerialTransferDevice::writeBytes(const uint8_t* data, size_t len) {
  // logSerial.write() returns a SHORT count when the USB-CDC TX ring stays full
  // past HWCDC's ~100ms tx timeout (host slow to drain — e.g. a download client
  // that reads in small chunks with work between reads). The old code ignored
  // the return value and silently dropped the rest, corrupting downloads. Loop
  // over the remainder so we never drop; bail only if the host appears gone.
  size_t sent = 0;
  unsigned long lastProgressMs = millis();
  while (sent < len && !hostGone_) {
    const size_t n = logSerial.write(data + sent, len - sent);
    if (n > 0) {
      sent += n;
      lastProgressMs = millis();
    } else {
      hostGone_ = millis() - lastProgressMs > kWriteStallAbortMs;
      HalSystem::feedWatchdog();
      vTaskDelay(1);
    }
  }
}

bool SerialTransferDevice::fileBegin(const std::string& path) {
  Storage.ensureDirectoryExists(kBooksRoot);
  uploadName_ = baseName(path);
  if (!Storage.openFileForWrite("SerialTransfer", uploadPartPath(path), uploadFile_)) {
    emitStatus("Upload failed (open): %s", uploadName_.c_str());
    return false;
  }
  uploadPath_ = path;
  uploadOpen_ = true;
  coalesce_.clear();
  coalesce_.reserve(kCoalesceSize);
  uploadBytes_ = 0;
  uploadStartMs_ = millis();
  // Emitted before the protocol streams chunks; the activity paints it while no
  // SD/serial traffic is in flight, so there's no SPI contention.
  emitStatus("Receiving '%s'", uploadName_.c_str());
  return true;
}

bool SerialTransferDevice::flushCoalesceBuffer() {
  if (coalesce_.empty()) return true;
  const size_t written = uploadFile_.write(coalesce_.data(), coalesce_.size());
  const bool ok = written == coalesce_.size();
  coalesce_.clear();
  return ok;
}

bool SerialTransferDevice::fileWrite(const uint8_t* data, size_t len) {
  if (!uploadOpen_) return false;
  // Feed the task WDT once per chunk so a long steady upload (which never waits
  // in readByte) can't trip it.
  HalSystem::feedWatchdog();
  uploadBytes_ += static_cast<uint32_t>(len);
  // Buffer into a larger block; flush when full. This lets the protocol ACK each
  // 2048-byte chunk without waiting on a fresh SD/FAT block write every time —
  // SD latency is amortized across ~16 KB writes instead of paid per chunk.
  coalesce_.insert(coalesce_.end(), data, data + len);
  if (coalesce_.size() >= kCoalesceSize) return flushCoalesceBuffer();
  return true;
}

void SerialTransferDevice::fileEnd(bool keep) {
  if (!uploadOpen_) return;
  bool ok = keep;
  if (keep) ok = flushCoalesceBuffer();
  // close() writes the last cached sector and the directory entry: a failure there leaves the
  // upload cut short.
  if (!uploadFile_.close()) ok = false;
  uploadOpen_ = false;
  std::vector<uint8_t>().swap(coalesce_);
  const std::string partPath = uploadPartPath(uploadPath_);
  if (ok) ok = FileReplace::replace(partPath.c_str(), uploadPath_.c_str());

  if (ok) {
    const unsigned long elapsed = millis() - uploadStartMs_;
    const unsigned long kbps =
        elapsed > 0 ? (static_cast<unsigned long>(uploadBytes_) * 1000UL) / (elapsed * 1024UL) : 0;
    // LOG_INF is muted on the wire during a transfer but still hits the RTC ring
    // buffer (getLastLogs) for post-hoc debugging.
    LOG_INF("SXF", "Upload %s: %u bytes in %lu ms (~%lu KB/s)", uploadPath_.c_str(),
            static_cast<unsigned>(uploadBytes_), elapsed, kbps);
    // The host waits for the answer that follows, 10 s and more (tools/serial_transfer.py, MicroReader's Calibre
    // plugin): the old layout is set aside, and tidy() deletes it.
    clearBookCacheIfNeeded(cardPath(uploadPath_), BookCache::Keep::ReadingState, BookCache::Removal::SetAside);
    tidyDue_ = true;
    const unsigned long kb = (static_cast<unsigned long>(uploadBytes_) + 1023UL) / 1024UL;
    emitStatus("Saved '%s': %lu KB in %lu.%lus (%lu KB/s)", uploadName_.c_str(), kb, elapsed / 1000UL,
               (elapsed % 1000UL) / 100UL, kbps);
  } else {
    // Caller asked to discard (timeout/CRC mismatch), or the final flush, close or replace failed.
    Storage.remove(partPath.c_str());
    emitStatus("Upload failed: '%s'", uploadName_.c_str());
  }
}

bool SerialTransferDevice::fileReadBegin(const std::string& path, uint32_t& outSize) {
  // The card's bytes: a protected book's cache files leave enciphered, as they are on the card (HalStorage::openRaw).
  downloadFile_ = Storage.openRaw(path.c_str());
  if (!downloadFile_ || downloadFile_.isDirectory()) {
    emitStatus("Download failed (open): %s", baseName(path).c_str());
    return false;
  }
  downloadName_ = baseName(path);
  outSize = static_cast<uint32_t>(downloadFile_.size());
  downloadBytes_ = 0;
  downloadStartMs_ = millis();
  emitStatus("Sending '%s'", downloadName_.c_str());
  return true;
}

size_t SerialTransferDevice::fileRead(uint8_t* buf, size_t len) {
  // Feed the task WDT once per chunk (a long download never waits in readByte).
  HalSystem::feedWatchdog();
  const int n = downloadFile_.read(buf, len);
  if (n <= 0) return 0;
  downloadBytes_ += static_cast<uint32_t>(n);
  return static_cast<size_t>(n);
}

void SerialTransferDevice::fileReadEnd() {
  downloadFile_.close();
  const unsigned long elapsed = millis() - downloadStartMs_;
  const unsigned long kbps =
      elapsed > 0 ? (static_cast<unsigned long>(downloadBytes_) * 1000UL) / (elapsed * 1024UL) : 0;
  const unsigned long kb = (static_cast<unsigned long>(downloadBytes_) + 1023UL) / 1024UL;
  LOG_INF("SXF", "Download %s: %u bytes in %lu ms (~%lu KB/s)", downloadName_.c_str(),
          static_cast<unsigned>(downloadBytes_), elapsed, kbps);
  emitStatus("Sent '%s': %lu KB in %lu.%lus (%lu KB/s)", downloadName_.c_str(), kb, elapsed / 1000UL,
             (elapsed % 1000UL) / 100UL, kbps);
}

bool SerialTransferDevice::listDirBegin(const std::string& path) {
  dirHandle_ = Storage.open(path.c_str());
  if (!dirHandle_ || !dirHandle_.isDirectory()) {
    if (dirHandle_) dirHandle_.close();
    emitStatus("List failed: %s", path.c_str());
    return false;
  }
  dirHandle_.rewindDirectory();
  dirWhole_ = true;
  emitStatus("Listing %s", path.c_str());
  return true;
}

bool SerialTransferDevice::listDirNext(serialtransfer::DirEntry& out) {
  char name[FsHelpers::MAX_FILE_NAME_BYTES];
  HalFile entry = dirHandle_.openNextFile();
  while (entry && entry.getName(name, sizeof(name)) == 0) {
    LOG_ERR("SXF", "Cannot name an entry of the folder; it is left out");
    dirWhole_ = false;
    entry = dirHandle_.openNextFile();
  }
  if (!entry) return false;  // end of directory
  out.name = name;
  out.isDir = entry.isDirectory();
  out.size = out.isDir ? 0 : static_cast<uint32_t>(entry.size());
  out.mtime = 0;
  uint16_t fdate = 0, ftime = 0;
  if (entry.getModifyDateTime(&fdate, &ftime)) out.mtime = fatToUnix(fdate, ftime);
  entry.close();
  return true;
}

bool SerialTransferDevice::listDirEnd() {
  const bool whole = dirWhole_ && dirHandle_ && !dirHandle_.listingCut();
  if (dirHandle_) dirHandle_.close();
  return whole;
}

bool SerialTransferDevice::renameFile(const std::string& src, const std::string& dst) {
  const bool ok = FileRespell::isRespelling(src.c_str(), dst.c_str()) ? FileRespell::respell(src.c_str(), dst.c_str())
                                                                      : Storage.rename(src.c_str(), dst.c_str());
  // A book (or a folder of them) renamed from the host keeps its position and bookmarks, as it
  // does when moved through the web server, WebDAV or the file browser.
  if (ok) BookRelocation::moved(src, dst);
  emitStatus(ok ? "Moved '%s'" : "Move failed: '%s'", baseName(src).c_str());
  return ok;
}

bool SerialTransferDevice::makeDir(const std::string& path) {
  const bool ok = Storage.mkdir(path.c_str());
  emitStatus(ok ? "Created '%s'" : "Mkdir failed: '%s'", baseName(path).c_str());
  return ok;
}

struct SerialTransferDevice::BookWalk {
  SerialTransferDevice& device;
  const serialtransfer::BookSink found;
  void* const foundCtx;
  RecentBooksStore::Lookup recents{};  // the list's table read once for every book's lookup
  unsigned long lastSentMs = millis();
  unsigned books = 0;

  // Asked at each file and folder: keeps the host waiting, and says whether there still is one.
  bool goOn() {
    if (millis() - lastSentMs >= kListQuietMs) {
      const uint8_t blank = ' ';
      device.writeBytes(&blank, 1);
      lastSentMs = millis();
    }
    return !device.hostGone_;
  }

  static bool hidden(const std::string& path) { return path[path.rfind('/') + 1] == '.'; }

  static bool enter(const std::string& path, void* ctx) {
    static_cast<BookWalk*>(ctx)->goOn();
    return !hidden(path);
  }

  static bool visit(const std::string& path, void* ctx) {
    auto& walk = *static_cast<BookWalk*>(ctx);
    if (!walk.goOn()) return false;
    if (hidden(path) || !FsHelpers::hasEpubExtension(path)) return true;
    serialtransfer::BookEntry book;
    book.path = path;
    // Title and author of a book that has been opened before; otherwise they stay empty, and the host falls back to the
    // file name. No book is opened for them.
    RecentBook recent;
    if (walk.recents.find(path, recent)) {
      book.title = std::move(recent.title);
      book.author = std::move(recent.author);
    }
    walk.found(walk.foundCtx, book);
    walk.lastSentMs = millis();
    ++walk.books;
    return !walk.device.hostGone_;
  }
};

bool SerialTransferDevice::listBooks(const serialtransfer::BookSink found, void* ctx) {
  emitStatus("Listing books...");
  BookWalk walk{*this, found, ctx};
  const bool whole = FolderWalk::eachFile("/", BookWalk::visit, &walk, BookWalk::enter);
  emitStatus(whole ? "Listed %u book(s)" : "Listed %u book(s), not all", walk.books);
  return whole;
}

bool SerialTransferDevice::removeFile(const std::string& path) {
  // A file, or a folder with what is in it (file managers empty a folder, then remove it). The place and the bookmarks
  // go with a book, or the next one uploaded under its name would open there.
  // Never the root, which is what an empty path or "/Books/.." comes to: that is the whole card.
  const std::string item = cardPath(path);
  const bool ok = item != "/" && removeWithBookCaches(item, BookCache::Removal::SetAside);
  tidyDue_ = true;
  emitStatus(ok ? "Removed '%s'" : "Remove failed: '%s'", baseName(path).c_str());
  return ok;
}

std::string SerialTransferDevice::statusLine() {
  char buf[96];
  snprintf(buf, sizeof(buf), "free=%u min=%u total=%u", static_cast<unsigned>(ESP.getFreeHeap()),
           static_cast<unsigned>(ESP.getMinFreeHeap()), static_cast<unsigned>(ESP.getHeapSize()));
  return std::string(buf);
}

std::string SerialTransferDevice::uploadDestination(const std::string& name) {
  // Strip any path components the host may have sent; we control the folder.
  std::string base = name;
  const size_t slash = base.find_last_of("/\\");
  if (slash != std::string::npos) base = base.substr(slash + 1);
  std::string dest = kBooksRoot;
  dest += '/';
  dest += base;
  return dest;
}
