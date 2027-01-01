#include "RecentBookMetadata.h"

#include <Epub.h>
#include <FsHelpers.h>
#include <HalStorage.h>
#include <Logging.h>
#include <SidecarFiles.h>

#include "RecentBooksStore.h"
#include "activities/home/BookDetails.h"

namespace RecentBookMetadata {
namespace {

// "Series #3", or just "Series" without an index.
std::string seriesLabel(const std::string& series, const std::string& index) {
  return !series.empty() && !index.empty() ? series + " #" + index : series;
}

uint32_t mixU32(uint32_t hash, const uint32_t value) {
  for (int i = 0; i < 4; ++i) {
    hash ^= static_cast<uint8_t>((value >> (i * 8)) & 0xFFu);
    hash *= 16777619u;
  }
  return hash;
}

// Combined fingerprint of the .opf sidecar and the book file's size + modify timestamp so replacing
// a book under the same filename (via Web, Calibre, OPDS, or USB/SD) refreshes Home's title/author/
// series without waiting for the book to be reopened.
uint32_t bookContentStamp(const std::string& path) {
  const uint32_t sidecar = SidecarFiles::metadataStamp(path);
  FsFile f = Storage.open(path.c_str());
  if (!f) return sidecar;
  const uint64_t size = f.size();
  uint16_t pdate = 0;
  uint16_t ptime = 0;
  const uint32_t modified = f.getModifyDateTime(&pdate, &ptime) ? ((static_cast<uint32_t>(pdate) << 16) | ptime) : 0;
  f.close();
  uint32_t h = mixU32(2166136261u, sidecar);
  h = mixU32(h, static_cast<uint32_t>(size));
  h = mixU32(h, static_cast<uint32_t>(size >> 32));
  h = mixU32(h, modified);
  return h == 0 ? 1u : h;
}

}  // namespace

bool isBookOfEpubReader(const std::string& path) {
  return FsHelpers::hasEpubExtension(path) || FsHelpers::hasTextBookExtension(path);
}

uint32_t openStamp(const std::string& path) { return bookContentStamp(path); }

bool refreshFromSidecar(RecentBook& book) {
  const uint32_t stamp = bookContentStamp(book.path);
  if (stamp == book.metadataStamp) return false;
  if (isBookOfEpubReader(book.path)) {
    // The same load the reader's metadata comes from, so a removed sidecar restores the embedded values rather than
    // leaving the old override, and an overwritten book clears stale book.bin before re-reading.
    Epub epub(book.path, "/.crosspoint");
    if (!epub.loadForMetadata()) {
      LOG_DBG("RBS", "Metadata or book changed but book did not load, keeping entry: %s", book.path.c_str());
      return false;
    }
    book.title = epub.getTitle();
    book.author = epub.getAuthor();
    book.series = seriesLabel(epub.getSeries(), epub.getSeriesIndex());
  } else {
    // XTC: the lookup the Library's Details view uses, the sidecar over the book's own header.
    BookDetails details;
    if (!BookDetailsLookup::cached(book.path, 0, details) && !BookDetailsLookup::parse(book.path, 0, details)) {
      return false;
    }
    // No title means the file name; keeping the old one would show a removed sidecar's.
    book.title = details.title.empty() ? book.path.substr(book.path.rfind('/') + 1) : details.title;
    book.author = details.author;
    book.series = seriesLabel(details.series, details.seriesIndex);
  }
  LOG_DBG("RBS", "Book or sidecar metadata changed, refreshing entry: %s", book.path.c_str());
  book.metadataStamp = stamp;
  return true;
}

std::string overridesCacheDir(const std::string& path) {
  return isBookOfEpubReader(path) ? Epub::cachePathFor(path, "/.crosspoint") : std::string();
}

}  // namespace RecentBookMetadata
