#include "BookDetails.h"

#include <Epub.h>
#include <Epub/MetadataSidecar.h>
#include <FsHelpers.h>
#include <HalStorage.h>
#include <SidecarFiles.h>
#include <Txt.h>
#include <Xtc.h>

#include "activities/reader/ReaderActivity.h"

namespace {

// details.bin sits with the book's other cache files, whatever its format.
std::string detailsPath(const std::string& bookPath) { return ReaderActivity::bookCacheDir(bookPath) + "/details.bin"; }

uint32_t mixStamp(uint32_t hash, const uint32_t value) {
  for (int i = 0; i < 4; ++i) {
    hash ^= static_cast<uint8_t>((value >> (i * 8)) & 0xFFu);
    hash *= 16777619u;
  }
  return hash;
}

// Stat the book file to resolve an omitted size (callers that pass 0) and capture its FAT modify
// timestamp so same-size external overwrites also invalidate details.bin.
void statBookFile(const std::string& bookPath, const uint32_t knownSize, uint32_t& outSize, uint32_t& outModified) {
  outSize = knownSize;
  outModified = 0;
  FsFile f = Storage.open(bookPath.c_str());
  if (!f) return;
  if (outSize == 0) outSize = static_cast<uint32_t>(f.size());
  uint16_t pdate = 0;
  uint16_t ptime = 0;
  if (f.getModifyDateTime(&pdate, &ptime)) {
    outModified = (static_cast<uint32_t>(pdate) << 16) | ptime;
  }
  f.close();
}

uint32_t detailsStamp(const std::string& bookPath, const uint32_t bookModified) {
  const uint32_t sidecar = SidecarFiles::metadataStamp(bookPath);
  if (bookModified == 0) return sidecar;
  uint32_t h = mixStamp(2166136261u, sidecar);
  h = mixStamp(h, bookModified);
  return h == 0 ? 1u : h;
}

// The sidecar over what the book said of itself, field by field: an empty sidecar field leaves the
// book's own. False when the sidecar is there but could not be read just now -- for want of memory,
// most likely -- in which case nothing may be recorded: the book would show without its sidecar's
// labels until the sidecar is edited.
bool applySidecar(const std::string& bookPath, BookDetails& out) {
  MetadataSidecarFields sidecar;
  const MetadataSidecar::Result result = MetadataSidecar::read(bookPath, sidecar);
  if (result == MetadataSidecar::Result::Unavailable) return false;
  if (result != MetadataSidecar::Result::Read) return true;
  if (!sidecar.title.empty()) out.title = sidecar.title;
  if (!sidecar.author.empty()) out.author = sidecar.author;
  MetadataSidecar::overlayPrimaryAuthor(sidecar, out.primaryAuthor, out.authorSort);
  if (!sidecar.series.empty()) out.series = sidecar.series;
  if (!sidecar.seriesIndex.empty()) out.seriesIndex = sidecar.seriesIndex;
  if (!sidecar.isbn.empty()) out.isbn = sidecar.isbn;
  if (!sidecar.asin.empty()) out.asin = sidecar.asin;
  return true;
}

}  // namespace

namespace BookDetailsLookup {

// details.bin only, never book.bin. Epub::loadForMetadata() reads book.bin when it is current but
// quietly falls back to the ~300 ms OPF parse when it is from an older cache version -- which after
// a firmware update is every book on the card -- and this runs while a page is being drawn.
bool cached(const std::string& bookPath, const uint32_t bookSize, BookDetails& out) {
  // A TXT or Markdown book says nothing about itself: without a sidecar there is nothing to look up,
  // and the view titles it by its filename. An existence probe, not the sidecar's hash.
  const bool describesItself = FsHelpers::hasEpubExtension(bookPath) || FsHelpers::hasXtcExtension(bookPath);
  if (!describesItself && SidecarFiles::metadataPath(bookPath).empty()) {
    out = {};
    return true;
  }
  const std::string path = detailsPath(bookPath);
  // Most misses are books never seen before: answer those without hashing the sidecar.
  if (!Storage.exists(path.c_str())) return false;
  uint32_t effectiveSize = 0;
  uint32_t modified = 0;
  statBookFile(bookPath, bookSize, effectiveSize, modified);
  return BookDetailsCache::read(path, effectiveSize, detailsStamp(bookPath, modified), out);
}

bool parse(const std::string& bookPath, const uint32_t bookSize, BookDetails& out, BuildArena* scratch) {
  out = {};
  if (FsHelpers::hasEpubExtension(bookPath)) {
    Epub epub(bookPath, "/.crosspoint");
    // Past book.bin, which keeps no primary author: one OPF parse per book, then details.bin has it.
    // The .opf sidecar is applied by the load.
    if (!epub.loadForMetadata(scratch, /*useBookBin=*/false)) return false;
    out.title = epub.getTitle();
    out.author = epub.getAuthor();
    out.primaryAuthor = epub.getPrimaryAuthor();
    out.authorSort = epub.getAuthorSort();
    out.series = epub.getSeries();
    out.seriesIndex = epub.getSeriesIndex();
    out.isbn = epub.getIsbn();
    out.asin = epub.getAsin();
    epub.setupCacheDir();
  } else if (FsHelpers::hasXtcExtension(bookPath)) {
    Xtc xtc(bookPath, "/.crosspoint");
    if (!xtc.load()) return false;
    out.title = xtc.getTitle();
    out.author = xtc.getAuthor();
    out.primaryAuthor = out.author;  // an XTC header names one author
    if (!applySidecar(bookPath, out)) return false;
    xtc.setupCacheDir();
  } else {
    // TXT and Markdown: the sidecar is all there is. Recorded even when it gave nothing (a malformed
    // sidecar), so the book is not read again on every visit; editing the sidecar changes its stamp.
    if (!applySidecar(bookPath, out)) return false;
    Txt(bookPath, "/.crosspoint").setupCacheDir();
  }
  uint32_t effectiveSize = 0;
  uint32_t modified = 0;
  statBookFile(bookPath, bookSize, effectiveSize, modified);
  BookDetailsCache::write(detailsPath(bookPath), effectiveSize, detailsStamp(bookPath, modified), out);
  return true;
}

}  // namespace BookDetailsLookup
