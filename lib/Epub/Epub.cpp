#include "Epub.h"

#include <Bitmap.h>
#include <BookCache.h>
#include <BookKey.h>
#include <BookSession.h>
#include <BufferedFileIO.h>
#include <CacheAtRest.h>
#include <CooperativeAbort.h>
#include <FsHelpers.h>
#include <HalStorage.h>
#include <HeapFit.h>
#include <I18n.h>
#include <ImageToBmp.h>
#include <InflateReader.h>
#include <JpegToBmpConverter.h>
#include <Logging.h>
#include <PassTable.h>
#include <PngToBmpConverter.h>
#include <ProtectionManifest.h>
#include <Serialization.h>
#include <SidecarFiles.h>
#include <ZipFile.h>
#include <esp_system.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <deque>
#include <iterator>
#include <limits>
#include <optional>

#include "Epub/BodySize.h"
#include "Epub/CoverImageRefScanner.h"
#include "Epub/CoverThumbSession.h"
#include "Epub/HashUtils.h"
#include "Epub/HeadingCarry.h"
#include "Epub/ImageFormatDetector.h"
#include "Epub/MetadataSidecar.h"
#include "Epub/NavCoverScanner.h"
#include "Epub/SpineHrefMatch.h"
#include "Epub/SpinePageIndex.h"
#include "Epub/TextBook.h"
#include "Epub/TocFallbackPolicy.h"
#include "Epub/parsers/ContainerParser.h"
#include "Epub/parsers/ContentOpfParser.h"
#include "Epub/parsers/PageListSink.h"
#include "Epub/parsers/PageMapParser.h"
#include "Epub/parsers/TocNavParser.h"
#include "Epub/parsers/TocNcxParser.h"

namespace {

// What readItemContentsToStream needs of a lent region to read through it: the 1 KB read buffer
// and the largest inflate ring, with their alignment.
size_t streamScratchBytes() { return 1024 + InflateReader::ringSizeFor(0) + 2 * alignof(std::max_align_t); }

// Whether readItemContentsToStream reads through `arena`; else its buffers and the inflate ring are on the heap.
bool hostsStreamRead(const BuildArena* arena) {
  return arena != nullptr && arena->valid() && arena->capacity() - arena->used() >= streamScratchBytes();
}

// A spine idref table in the lent region smaller than this is not worth taking from it.
constexpr size_t OPF_SPINE_MIN_ENTRIES = 128;

// Bytes ImageFormatDetector::detect(FsFile&) sniffs. Also the threshold at which "this is not a
// format we support" becomes a PERMANENT answer rather than "the extractor hasn't got that far yet".
constexpr uint32_t COVER_FORMAT_SNIFF_BYTES = ImageFormatDetector::kSniffBytes;

// Whether the picture has its format's end mark at its end. One without may still be whole (Epub::coverImageWhole()).
bool endsWithItsEndMark(FsFile& imageFile, ImageFormatDetector::Format format) {
  const uint32_t size = imageFile.size();
  if (format == ImageFormatDetector::Format::Jpeg) {
    constexpr uint32_t TAIL_BYTES = 64;
    const uint32_t tailSize = std::min(size, TAIL_BYTES);
    if (tailSize < 2 || !imageFile.seek(size - tailSize)) return false;

    uint8_t tail[TAIL_BYTES];
    const int readBytes = imageFile.read(tail, tailSize);
    for (int i = readBytes - 2; i >= 0; i--) {
      if (tail[i] == 0xFF && tail[i + 1] == 0xD9) return true;
    }
    return false;
  }

  if (format == ImageFormatDetector::Format::Png) {
    if (size < 12 || !imageFile.seek(size - 8)) return false;
    uint8_t chunkType[4] = {};
    return imageFile.read(chunkType, sizeof(chunkType)) == sizeof(chunkType) && memcmp(chunkType, "IEND", 4) == 0;
  }

  return format != ImageFormatDetector::Format::Unknown;
}

// How strongly an image's file name (its stem, lowercased) says it is the cover: 3 for the cover
// itself, 2 for a variant of it, 1 for a title page, 0 for anything else. A bare "title" does not
// count: it is a title banner at least as often as the cover. A back cover is no cover.
// After witchling-reader commit 5b62bbee (syfq91), which scores the names the same way.
int coverNameRank(const std::string_view stem) {
  for (const char* name :
       {"cover", "frontcover", "front-cover", "front_cover", "cover-image", "coverimage", "cover_image", "bookcover"}) {
    if (stem == name) return 3;
  }
  const auto endsWith = [&stem](const std::string_view s) {
    return stem.size() >= s.size() && stem.substr(stem.size() - s.size()) == s;
  };
  if (stem.find("back") == std::string_view::npos &&
      (stem.substr(0, 5) == "cover" || endsWith("_cover") || endsWith("-cover"))) {
    return 2;
  }
  for (const char* name : {"titlepage", "title-page", "title_page"}) {
    if (stem == name) return 1;
  }
  return 0;
}

// A markup document rather than a picture: an SVG wrapper (or an XHTML page) named as the cover.
bool isCoverWrapperDocument(const std::string& href) {
  for (const char* ext : {".svg", ".xhtml", ".html", ".htm"}) {
    if (FsHelpers::checkFileExtension(href, ext)) return true;
  }
  return false;
}

// A reference made inside a document, resolved against the document's own folder; empty for none.
std::string resolveInFolderOf(const std::string& docHref, const std::string_view ref) {
  if (ref.empty()) return {};
  return FsHelpers::bookPathOf(std::string_view(docHref).substr(0, docHref.rfind('/') + 1), ref);
}

}  // namespace

bool Epub::findContentOpfFile(std::string* contentOpfFile) const {
  const auto containerPath = "META-INF/container.xml";
  size_t containerSize;

  // Get file size without loading it all into heap
  if (!getItemSize(containerPath, &containerSize)) {
    LOG_ERR("EBP", "Could not find or size META-INF/container.xml");
    return false;
  }

  ContainerParser containerParser(containerSize);

  if (!containerParser.setup()) {
    return false;
  }

  // Stream read (reusing your existing stream logic)
  if (!readItemContentsToStream(containerPath, containerParser, 512)) {
    LOG_ERR("EBP", "Could not read META-INF/container.xml");
    return false;
  }

  // Extract the result
  if (containerParser.fullPath.empty()) {
    LOG_ERR("EBP", "Could not find valid rootfile in container.xml");
    return false;
  }

  *contentOpfFile = std::move(containerParser.fullPath);
  // The path is an address, in which a space is "%20" (EPUB 3.3, 4.2.6.3.1.3). A book may give the archive's path as
  // it is instead, so that one is looked for first.
  size_t opfSize;
  if (contentOpfFile->find('%') != std::string::npos && !getItemSize(*contentOpfFile, &opfSize)) {
    std::string decoded = FsHelpers::bookPathOf({}, *contentOpfFile);
    if (getItemSize(decoded, &opfSize)) *contentOpfFile = std::move(decoded);
  }
  return true;
}

Epub::Epub(std::string filepath, const std::string& cacheDir) : filepath(std::move(filepath)) {
  cachePath = cachePathFor(this->filepath, cacheDir);
  if (const TextFormat* const text = TextFormat::of(format())) {
    txt_ = makeUniqueNoThrow<TextBook>(*text, this->filepath, cachePath);
    if (!txt_) LOG_ERR("EBP", "OOM: the text of %s", this->filepath.c_str());
  }
}

Epub::~Epub() = default;

std::string Epub::cachePathFor(const std::string& filepath, const std::string& cacheDir) {
  // create a cache key based on the filepath
  // A text keeps the folder that Txt gives it, which its cover and its older reading state are in.
  return cacheDir + (isTextFile(formatOf(filepath)) ? "/txt_" : "/epub_") +
         std::to_string(std::hash<std::string>{}(filepath));
}

BookFormat Epub::formatOf(const std::string& filepath) {
  if (FsHelpers::hasTxtExtension(filepath)) return BookFormat::Txt;
  if (FsHelpers::hasMarkdownExtension(filepath)) return BookFormat::Markdown;
  return BookFormat::Epub;
}

bool Epub::tocAnchorsStartPages() const {
  const TextFormat* const text = TextFormat::of(format());
  return text == nullptr || !text->headingsShareItems;
}

bool Epub::parseContentOpf(BookMetadataCache::BookMetadata& bookMetadata, OpfCacheMode cacheMode) {
  const unsigned long opfParseStart = millis();
  std::string contentOpfFilePath;
  if (!findContentOpfFile(&contentOpfFilePath)) {
    LOG_ERR("EBP", "Could not find content.opf in zip");
    return false;
  }

  contentBasePath = contentOpfFilePath.substr(0, contentOpfFilePath.find_last_of('/') + 1);

  LOG_DBG("EBP", "Parsing content.opf: %s", contentOpfFilePath.c_str());

  size_t contentOpfSize;
  if (!getItemSize(contentOpfFilePath, &contentOpfSize)) {
    LOG_ERR("EBP", "Could not get size of content.opf");
    return false;
  }
  LOG_DBG("EBP", "content.opf size=%zu bytes", contentOpfSize);

  ContentOpfParser opfParser(getCachePath(), getBasePath(), contentOpfSize,
                             cacheMode == OpfCacheMode::Enabled ? bookMetadataCache.get() : nullptr);
  if (!opfParser.setup()) {
    LOG_ERR("EBP", "Could not setup content.opf parser");
    return false;
  }
  // The spine's idref table, from the region lent to load() when it has room beside what the
  // stream read below takes: reserved first, so the read's block nests above it and is released
  // before it (BuildArena is LIFO). Without it the parser sizes a table from the heap.
  PassTable<ContentOpfParser::SpineTarget> spineTable;
  if (cacheMode == OpfCacheMode::Enabled) {
    spineTable = PassTable<ContentOpfParser::SpineTarget>::fromRegion(loadScratch_, UINT16_MAX, OPF_SPINE_MIN_ENTRIES,
                                                                      0, streamScratchBytes());
    opfParser.lendSpineTable(spineTable.entries(), spineTable.capacity());
  }

  const bool opfRead = readItemContentsToStream(contentOpfFilePath, opfParser, 1024);
  // The read's block is back; the table's goes too, before anything else takes the region.
  opfParser.lendSpineTable(nullptr, 0);
  spineTable = PassTable<ContentOpfParser::SpineTarget>();
  if (!opfRead) {
    LOG_ERR("EBP", "Could not read content.opf");
    return false;
  }

  // Grab data from opfParser into epub
  bookMetadata.title = opfParser.title;
  bookMetadata.author = opfParser.author;
  bookMetadata.language = opfParser.language;
  bookMetadata.pageProgression = opfParser.pageProgression;
  bookMetadata.coverItemHref = opfParser.coverItemHref;
  bookMetadata.series = opfParser.series;
  bookMetadata.seriesIndex = opfParser.seriesIndex;
  bookMetadata.description = std::move(opfParser.description);
  bookMetadata.primaryAuthor = opfParser.primaryAuthor;
  bookMetadata.authorSort = opfParser.authorSort;
  bookMetadata.isbn = opfParser.isbn;
  bookMetadata.asin = opfParser.asin;

  // The manifest can name an SVG wrapper as the cover image instead of the picture itself:
  //
  //   <item properties="cover-image" media-type="image/svg+xml" href="cover.svg"/>
  //   cover.svg: <svg viewBox="0 0 1135 1600"><image xlink:href="cover.jpg"/></svg>
  //
  // Cover and thumbnail generation decode JPEG and PNG only, so the picture inside is the cover. A
  // wrapper that holds none is dropped, and the fallbacks below look for one instead.
  // Ported from crosspoint-reader PR #3539 (OSAKANA TARO, @osakanataro).
  if (isCoverWrapperDocument(bookMetadata.coverItemHref)) {
    std::string inWrapper = findCoverImageInDocument(bookMetadata.coverItemHref);
    if (inWrapper.empty()) {
      LOG_DBG("EBP", "Cover document holds no JPEG/PNG reference: %s", bookMetadata.coverItemHref.c_str());
    } else {
      LOG_DBG("EBP", "Cover document %s wraps %s", bookMetadata.coverItemHref.c_str(), inWrapper.c_str());
    }
    bookMetadata.coverItemHref = std::move(inWrapper);
  }

  // What turned out to be no picture, for the search by name below: a handful at most.
  std::vector<std::string> refused;
  auto hasReadableCover = [&](const std::string& path) {
    if (path.empty()) return false;
    if (usableAsCover(path)) return true;
    refused.push_back(FsHelpers::normalisePath(path));
    return false;
  };

  // Without a cover picture from the manifest, or with one missing from the archive or in a format
  // no decoder takes (an AVIF named cover.png, an empty file), the fallbacks below run in turn, the
  // book's own word first. Each counts only when it leads to a picture in the archive. First a
  // <meta name="cover"> that names a page rather than a picture (it used to be dropped; after
  // witchling-reader commit 5b62bbee, syfq91), then the guide's cover page.
  bool haveCover = hasReadableCover(bookMetadata.coverItemHref);
  if (!haveCover && !bookMetadata.coverItemHref.empty()) {
    LOG_DBG("EBP", "Manifest cover missing or no JPEG/PNG, trying the fallbacks: %s",
            bookMetadata.coverItemHref.c_str());
  }
  const auto takeCover = [&](const char* source, std::string found) {
    if (!hasReadableCover(found)) return;
    LOG_DBG("EBP", "Found cover image via %s: %s", source, found.c_str());
    bookMetadata.coverItemHref = std::move(found);
    haveCover = true;
  };
  if (!haveCover && !opfParser.metaCoverPageHref.empty()) {
    takeCover("meta cover page", coverPictureOf(opfParser.metaCoverPageHref));
  }
  if (!haveCover && !opfParser.guideCoverPageHref.empty()) {
    takeCover("guide", coverPictureOf(opfParser.guideCoverPageHref));
  }
  // Then the guesses, the free one first: a manifest item whose id says cover, the EPUB 3 nav
  // document's cover landmark (which means reading that document), and the file names.
  if (!haveCover && !opfParser.coverIdItemHref.empty()) {
    takeCover("manifest id", coverPictureOf(opfParser.coverIdItemHref));
  }
  if (!haveCover && !opfParser.tocNavPath.empty()) {
    takeCover("nav landmarks", findCoverLandmark(opfParser.tocNavPath));
  }

  // Not a cover, and with none found the book has none.
  if (!haveCover) bookMetadata.coverItemHref.clear();
  // The best name can belong to a file that is no picture too: then the next best one, a few times.
  constexpr int MAX_NAME_SCANS = 4;
  for (int scan = 0; scan < MAX_NAME_SCANS && !haveCover; ++scan) {
    // Single forward pass through the ZIP central directory. For each image entry, lowercase the
    // basename and rank it (coverNameRank); the best rank wins, and of one rank the first in the
    // archive. It used to be the first name known at all, so a title.png stored ahead of cover.png
    // was the cover. One SD scan regardless of EPUB size; a string is built only for a better rank.
    const unsigned long coverBatchStart = millis();
    int bestRank = 0;
    std::string bestName;
    ZipFile zip(filepath);
    primeZip(zip);
    const bool allNamed = zip.streamCentralDirectoryNames([&](std::string_view path) {
      if (bestRank == 3) return;  // nothing ranks higher
      if (!FsHelpers::hasJpgExtension(path) && !FsHelpers::hasPngExtension(path)) return;

      // Extract and lowercase the basename (after last '/').
      const size_t slash = path.rfind('/');
      const std::string_view name = (slash != std::string_view::npos) ? path.substr(slash + 1) : path;
      const size_t dot = name.rfind('.');
      const std::string_view stem = (dot != std::string_view::npos) ? name.substr(0, dot) : name;

      // Lowercase the stem into a small stack buffer — stems are short.
      char lower[64];
      if (stem.size() >= sizeof(lower)) return;
      for (size_t i = 0; i < stem.size(); ++i)
        lower[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(stem[i])));
      lower[stem.size()] = '\0';

      const int rank = coverNameRank(std::string_view{lower, stem.size()});
      if (rank > bestRank && std::find(refused.begin(), refused.end(), path) == refused.end()) {
        bestRank = rank;
        bestName = std::string{path};
      }
    });
    if (!allNamed) archiveUnread_ = true;

    LOG_DBG("EBP", "Cover ZIP scan: %s (rank %d) in %lu ms", bestName.empty() ? "no match" : bestName.c_str(), bestRank,
            millis() - coverBatchStart);
    if (bestName.empty()) break;
    takeCover("ZIP scan", std::move(bestName));
  }

  bookMetadata.textReferenceHref = opfParser.textReferenceHref;

  if (!opfParser.tocNcxPath.empty()) {
    tocNcxItem = opfParser.tocNcxPath;
  }

  if (!opfParser.tocNavPath.empty()) {
    tocNavItem = opfParser.tocNavPath;
  }

  if (!opfParser.pageMapPath.empty()) {
    pageMapItem = opfParser.pageMapPath;
  }

  if (!opfParser.cssFiles.empty()) {
    cssFiles = opfParser.cssFiles;
  }

  LOG_DBG("EBP", "parseContentOpf total=%lu ms", millis() - opfParseStart);
  LOG_DBG("EBP", "Successfully parsed content.opf");
  return true;
}

std::string Epub::findCoverLandmark(const std::string& navHref) const {
  // ~0.5 KB of fixed buffers, once per book that gets this far: on the heap, not the loop stack.
  const auto scanner = makeUniqueNoThrow<NavCoverScanner>();
  if (!scanner) {
    LOG_ERR("EBP", "No memory to scan nav document %s", navHref.c_str());
    return {};
  }
  if (!readItemContentsToStream(navHref, *scanner, 1024, scanner->stopFlag())) {
    LOG_DBG("EBP", "Could not read nav document %s", navHref.c_str());
  }
  // The landmark names the cover page (often with a #fragment), now and then the picture itself.
  const std::string_view landmark = scanner->result();
  return coverPictureOf(resolveInFolderOf(navHref, landmark.substr(0, landmark.find('#'))));
}

bool Epub::usableAsCover(const std::string& href) const {
  size_t size = 0;
  bool sizeExact = true;
  const ZipFile::Lookup found = lookUpItem(href, &size, &sizeExact);
  // A card that does not answer says nothing against the book's word.
  if (found != ZipFile::Lookup::Found) return found != ZipFile::Lookup::NotThere;

  // The entry as just looked up, from the memo: another lookup would walk the archive's directory again, on the X3 for
  // every book that opens the first time.
  uint8_t head[ImageFormatDetector::kSniffBytes];
  ZipFile::FileStatSlim stat = {};
  ZipFile zip(filepath);
  primeZip(zip);
  if (lookupItemStat(zip, FsHelpers::normalisePath(href), &stat) != ZipFile::Lookup::Found) return true;
  const size_t got = zip.readBytesFromStat(stat, head, sizeof(head), loadScratch_);
  adoptZipDetails(zip);
  // Neither does one that gives fewer bytes than the file has.
  if (got < sizeof(head) && !(sizeExact && got == size)) return true;
  switch (ImageFormatDetector::detect(head, got)) {
    case ImageFormatDetector::Format::Jpeg:
    case ImageFormatDetector::Format::Png:
      return true;
    case ImageFormatDetector::Format::Gif:  // no cover decoder takes one (generateCoverBmp())
    case ImageFormatDetector::Format::Unknown:
      break;
  }
  LOG_INF("EBP", "Not a cover, neither JPEG nor PNG inside: %s (%u bytes)", href.c_str(), static_cast<unsigned>(size));
  return false;
}

std::string Epub::coverPictureOf(const std::string& href) const {
  if (href.empty()) return {};
  if (FsHelpers::hasJpgExtension(href) || FsHelpers::hasPngExtension(href)) return href;
  return findCoverImageInDocument(href);
}

std::string Epub::findCoverImageInDocument(const std::string& docHref) const {
  // ~0.8 KB of fixed buffers, once per cover document scanned: on the heap, not the loop stack.
  const auto scanner = makeUniqueNoThrow<CoverImageRefScanner>();
  if (!scanner) {
    LOG_ERR("EBP", "No memory to scan cover document %s", docHref.c_str());
    return {};
  }
  if (!readItemContentsToStream(docHref, *scanner, 1024, scanner->stopFlag())) {
    LOG_DBG("EBP", "Could not read cover document %s", docHref.c_str());
  }
  const size_t count = scanner->candidateCount();
  if (count <= 1) return resolveInFolderOf(docHref, scanner->result());

  // Several pictures of the best kind: a cover page that shows the publisher's logo above the cover
  // art, say. The largest file is the cover. From witchling-reader commit 5b62bbee (syfq91).
  std::string best;
  size_t bestSize = 0;
  for (size_t i = 0; i < count; i++) {
    std::string path = resolveInFolderOf(docHref, scanner->candidate(i));
    size_t size = 0;
    if (lookUpItem(path, &size) != ZipFile::Lookup::NotThere && (best.empty() || size > bestSize) &&
        usableAsCover(path)) {
      best = std::move(path);
      bestSize = size;
    }
  }
  return best;
}

bool Epub::parseTocNcxFile(const bool writePageList) const {
  // the ncx file should have been specified in the content.opf file
  if (tocNcxItem.empty()) {
    LOG_DBG("EBP", "No ncx file specified");
    return false;
  }

  LOG_DBG("EBP", "Parsing toc ncx file: %s", tocNcxItem.c_str());

  size_t ncxSize = 0;
  if (!getItemSize(tocNcxItem, &ncxSize)) {
    if (writePageList) Storage.remove((getCachePath() + "/pagelist.bin").c_str());
    return false;
  }

  // Stream <pageList> entries straight to pagelist.bin (long printed-page lists used to
  // blow the X3 heap when accumulated in a std::vector — see PageListSink).
  std::optional<PageListSink> ncxPageListSink;
  if (writePageList) ncxPageListSink.emplace(getCachePath());
  // Relative to the NCX, as the nav's are to the nav (below): an NCX in another folder than the OPF linked one up.
  const std::string ncxContentBasePath = tocNcxItem.substr(0, tocNcxItem.find_last_of('/') + 1);
  TocNcxParser ncxParser(ncxContentBasePath, ncxSize, bookMetadataCache.get(),
                         ncxPageListSink ? &*ncxPageListSink : nullptr);

  if (!ncxParser.setup()) {
    LOG_ERR("EBP", "Could not setup toc ncx parser");
    if (ncxPageListSink) ncxPageListSink->discard();
    return false;
  }

  if (!readItemContentsToStream(tocNcxItem, ncxParser, 1024)) {
    LOG_ERR("EBP", "Could not stream toc ncx data");
    if (ncxPageListSink) ncxPageListSink->discard();
    return false;
  }

  // Flush u16 count + close pagelist.bin (or remove it if no <pageList> entries were
  // streamed). The section builder later reads this file to stamp printed-page labels
  // onto rendered pages without re-parsing the NCX.
  if (ncxPageListSink) ncxPageListSink->finalize();

  LOG_DBG("EBP", "Parsed TOC items");
  return true;
}

bool Epub::parseTocNavFile(const bool writePageList) const {
  // the nav file should have been specified in the content.opf file (EPUB 3)
  if (tocNavItem.empty()) {
    LOG_DBG("EBP", "No nav file specified");
    return false;
  }

  LOG_DBG("EBP", "Parsing toc nav file: %s", tocNavItem.c_str());

  size_t navSize = 0;
  if (!getItemSize(tocNavItem, &navSize)) {
    if (writePageList) Storage.remove((getCachePath() + "/pagelist.bin").c_str());
    return false;
  }

  // Note: We can't use `contentBasePath` here as the nav file may be in a different folder to the content.opf
  // and the HTMLX nav file will have hrefs relative to itself
  const std::string navContentBasePath = tocNavItem.substr(0, tocNavItem.find_last_of('/') + 1);
  // Stream <nav epub:type="page-list"> entries straight to pagelist.bin (see PageListSink).
  std::optional<PageListSink> navPageListSink;
  if (writePageList) navPageListSink.emplace(getCachePath());
  TocNavParser navParser(navContentBasePath, navSize, bookMetadataCache.get(),
                         navPageListSink ? &*navPageListSink : nullptr);

  if (!navParser.setup()) {
    LOG_ERR("EBP", "Could not setup toc nav parser");
    if (navPageListSink) navPageListSink->discard();
    return false;
  }

  if (!readItemContentsToStream(tocNavItem, navParser, 1024)) {
    LOG_ERR("EBP", "Could not stream toc nav data");
    if (navPageListSink) navPageListSink->discard();
    return false;
  }

  // Flush u16 count + close pagelist.bin (or remove it if no entries were streamed).
  if (navPageListSink) navPageListSink->finalize();

  LOG_DBG("EBP", "Parsed TOC nav items");
  return true;
}

bool Epub::parsePageMapFile() const {
  // EPUB 2.01 page-map.xml: a separate top-level manifest item with media-type
  // "application/oebps-page-map+xml". Structure is a flat list of <page name="..." href="..."/>.
  if (pageMapItem.empty()) {
    LOG_DBG("EBP", "No page-map file specified");
    return false;
  }

  LOG_DBG("EBP", "Parsing page-map file: %s", pageMapItem.c_str());

  size_t pageMapSize = 0;
  if (!getItemSize(pageMapItem, &pageMapSize)) {
    Storage.remove((getCachePath() + "/pagelist.bin").c_str());
    return false;
  }

  // page-map hrefs are relative to the page-map file itself (typically content.opf's dir).
  const std::string pageMapBasePath = pageMapItem.substr(0, pageMapItem.find_last_of('/') + 1);
  // Stream page-map entries straight to pagelist.bin (see PageListSink).
  PageListSink pageMapPageListSink(getCachePath());
  PageMapParser pageMapParser(pageMapBasePath, pageMapSize, &pageMapPageListSink);

  if (!pageMapParser.setup()) {
    LOG_ERR("EBP", "Could not setup page-map parser");
    pageMapPageListSink.discard();
    return false;
  }

  if (!readItemContentsToStream(pageMapItem, pageMapParser, 1024)) {
    LOG_ERR("EBP", "Could not stream page-map data");
    pageMapPageListSink.discard();
    return false;
  }

  pageMapPageListSink.finalize();
  LOG_DBG("EBP", "Parsed page-map entries");
  return true;
}

void Epub::primeZip(ZipFile& zip) const {
  zip.seedLookupCursor(zipLookupCursor_);
  zip.seedKnownEntries(packageEntries_.get());
  // A lookup's read window comes out of the region lent to load() while it runs (released before
  // the lookup returns), else from the heap.
  zip.setLookupScratch(loadScratch_);
  zip.seedDetails(zipDetails_);
}

void Epub::adoptZipDetails(const ZipFile& zip) const {
  if (zip.lookupCursor() != 0) zipLookupCursor_ = zip.lookupCursor();
  const auto& d = zip.details();
  if (!d.isSet || zipDetails_.isSet) return;
  zipDetails_ = d;
}

ZipFile::Lookup Epub::lookupItemStat(ZipFile& zip, const std::string& path, ZipFile::FileStatSlim* out) const {
  if (statMemoValid_ && statMemoPath_ == path) {
    *out = statMemo_;
    return ZipFile::Lookup::Found;
  }
  const ZipFile::Lookup found = zip.lookUp(path.c_str(), out);
  if (found != ZipFile::Lookup::Found) return found;
  statMemoPath_ = path;
  statMemo_ = *out;
  statMemoValid_ = true;
  return found;
}

namespace {
// An OCF container's list of encrypted entries: a protected book has one (lib/BookProtection).
constexpr char ENCRYPTION_XML[] = "META-INF/encryption.xml";

// What a first open reads by name before it knows the names: container.xml names the OPF, the
// OPF the NCX and the stylesheets. Told apart by name and extension as the fingerprint walk meets
// them.
void notePackageDocument(void* const ctx, const std::string_view name, const ZipFile::FileStatSlim& stat) {
  if (name == "META-INF/container.xml" || name == ENCRYPTION_XML || FsHelpers::checkFileExtension(name, ".opf") ||
      FsHelpers::checkFileExtension(name, ".ncx") || FsHelpers::hasCssExtension(name)) {
    static_cast<ZipFile::KnownEntries*>(ctx)->add(name, stat);
  }
}
}  // namespace

bool Epub::computeZipFingerprint(uint64_t* out) const {
  if (!zipFingerprintComputed_ && !adoptRecordedFingerprint()) {
    ZipFile zip(filepath);
    primeZip(zip);
    // Noted for this instance's load() (see packageEntries_); none if the heap has no room.
    packageEntries_ = makeUniqueNoThrow<ZipFile::KnownEntries>();
    zipFingerprintValid_ = zip.contentFingerprint(&zipFingerprint_, packageEntries_ ? notePackageDocument : nullptr,
                                                  packageEntries_.get());
    if (!zipFingerprintValid_) packageEntries_.reset();
    zipFingerprintComputed_ = true;
    adoptZipDetails(zip);
  }
  if (!zipFingerprintValid_) return false;
  *out = zipFingerprint_;
  return true;
}

ZipFile::Lookup Epub::encryptionManifest() const {
  using Lookup = ZipFile::Lookup;
  if (hasEncryptionXml_ >= 0) return hasEncryptionXml_ != 0 ? Lookup::Found : Lookup::NotThere;
  Lookup found = Lookup::NotThere;
  // The walk noted every package document it passed: none noted means none, unless it ran out of room.
  if (packageEntries_ != nullptr &&
      (packageEntries_->find(ENCRYPTION_XML) != nullptr || !packageEntries_->overflowed())) {
    if (packageEntries_->find(ENCRYPTION_XML) != nullptr) found = Lookup::Found;
  } else {
    ZipFile zip(filepath);
    primeZip(zip);
    ZipFile::FileStatSlim stat = {};
    found = zip.lookUp(ENCRYPTION_XML, &stat);
    adoptZipDetails(zip);
  }
  if (found != Lookup::Unreadable) hasEncryptionXml_ = found == Lookup::Found ? 1 : 0;
  return found;
}

bool Epub::openProtection(const bool build) {
  protection_ = static_cast<uint8_t>(book_protection::OpenResult::Plain);
  if (txt_) return true;
  const ZipFile::Lookup listed = encryptionManifest();
  if (listed == ZipFile::Lookup::NotThere) return true;
  uint64_t fingerprint = 0;
  if (listed == ZipFile::Lookup::Unreadable || !computeZipFingerprint(&fingerprint)) {
    // The card does not give the whole directory. A book that lists encrypted entries, or that may (nothing says so,
    // but a key lies beside it), would be laid out from its ciphertext, so it waits for the next open. Any other opens
    // as a plain book, and nothing is recorded: a card that never reads this part again must not take it from its
    // reader.
    const bool plain = listed == ZipFile::Lookup::Found
                           ? book_protection::probeManifest(filepath).status == book_protection::ManifestStatus::Plain
                           : Storage.lookUp(bookkey::keyPath(filepath).c_str()) == HalStorage::Found::No;
    if (plain) return true;
    protection_ = static_cast<uint8_t>(book_protection::OpenResult::Unreadable);
    return false;
  }
  setupCacheDir();
  if (!encipherCacheIfProtected(build)) {
    protection_ = static_cast<uint8_t>(book_protection::OpenResult::Unreadable);
    return false;
  }
  const auto result = book_protection::openBook(filepath, cachePath, fingerprint, build, loadScratch_);
  protection_ = static_cast<uint8_t>(result);
  return result == book_protection::OpenResult::Plain || result == book_protection::OpenResult::Protected;
}

void Epub::attachKnownProtection() {
  protection_ = static_cast<uint8_t>(book_protection::OpenResult::Plain);
  if (txt_) return;
  if (ZipFile::isProtected(filepath)) {
    protection_ = static_cast<uint8_t>(book_protection::OpenResult::Protected);
    return;
  }
  // No manifest: never opened with a key, or plain. Its cover then reads as ciphertext and fails to
  // decode, which shows the placeholder.
  if (!Storage.exists(book_protection::manifestPath(cachePath).c_str())) return;
  // A book opened before its cache was enciphered: the next look at it (Home, the library) enciphers it, rather than
  // the next time it is read, which may be never.
  if (!encipherCacheIfProtected(false)) {
    protection_ = static_cast<uint8_t>(book_protection::OpenResult::Unreadable);
    return;
  }
  uint64_t fingerprint = 0;
  if (!computeZipFingerprint(&fingerprint)) return;
  protection_ = static_cast<uint8_t>(book_protection::openBook(filepath, cachePath, fingerprint, false, nullptr));
}

bool Epub::encipherCacheIfProtected(const bool probe) {
  if (book_protection::cacheEnciphered(cachePath)) return true;
  // Known protected by its marker (an enciphering cut short left it), by its manifest, or by its encryption.xml when
  // the caller may read it (an open that builds). A book that has neither is plain here; nothing of its text can reach
  // the folder before openBook() knows better.
  const bool known = Storage.cacheFolderEnciphered(cachePath.c_str()) ||
                     Storage.exists(book_protection::manifestPath(cachePath).c_str());
  if (!known &&
      !(probe && book_protection::probeManifest(filepath).status == book_protection::ManifestStatus::Protected)) {
    return true;
  }
  // The folder of a protected book holds its derived text, pictures and fonts, so it is enciphered (D2). One made
  // before holds them in the clear, or is a cache of the book's ciphertext: emptied first, the reading state kept.
  if (book_protection::encipherCache(filepath, cachePath)) return true;
  LOG_ERR("EBP", "Could not encipher the cache of %s: not opened", filepath.c_str());
  return false;
}

book_protection::OpenResult Epub::protectionResult() const {
  return static_cast<book_protection::OpenResult>(protection_);
}

namespace {
constexpr uint32_t FINGERPRINT_MAGIC = 0x31504658;  // "XFP1": the fingerprint alone
// "XFP2": the fingerprint, then the archive's facts (size, central-directory offset and size, entry count, modify
// stamp) and a flags byte (bit 0: META-INF/encryption.xml present). Firmware that knows only XFP1 takes it for no
// record, as for a cache from before fingerprints: it keeps the cache and writes XFP1 over it.
constexpr uint32_t FINGERPRINT_MAGIC_V2 = 0x32504658;
constexpr uint8_t RECORD_HAS_ENCRYPTION_XML = 0x01;
// The fingerprint and the bit above come from the whole directory. A walk that a read error cut short used to be taken
// for one, so a record without this bit has its facts made anew, once.
constexpr uint8_t RECORD_WHOLE_DIRECTORY = 0x02;
// The record after its magic: fingerprint 8, file size 4, central-directory offset 4 and size 4, entries 2, modify
// stamp 4, flags 1.
constexpr size_t RECORD_BODY_BYTES = 8 + 4 + 4 + 4 + 2 + 4 + 1;
constexpr const char* FINGERPRINT_FILE = "/fingerprint.bin";
constexpr const char* TOC_RETRY_FILE = "/toc.retry";
// Builds that may end without the TOC: the first one, then a retry on each of two later opens.
constexpr uint8_t MAX_TOC_LOSSES = 3;
}  // namespace

uint8_t Epub::readTocLossCount() const {
  if (tocLossCount_ >= 0) return static_cast<uint8_t>(tocLossCount_);
  // A plain open, not openFileForRead: the sidecar is absent for almost every book, and
  // openFileForRead logs every miss.
  FsFile f = Storage.open((cachePath + TOC_RETRY_FILE).c_str());
  uint8_t count = 0;
  if (f) {
    if (f.read(&count, 1) != 1) count = 0;
    f.close();
  }
  tocLossCount_ = count;
  return count;
}

void Epub::writeTocLossCount(const uint8_t count) const {
  FsFile f;
  if (!Storage.openFileForWrite("EBP", cachePath + TOC_RETRY_FILE, f)) {
    LOG_ERR("EBP", "Could not write TOC retry sidecar");
    return;
  }
  f.write(&count, 1);
  f.close();
  tocLossCount_ = count;
}

bool Epub::lostTocRetryDue() const {
  const uint8_t losses = readTocLossCount();
  return losses > 0 && losses < MAX_TOC_LOSSES;
}

bool Epub::readRecordedArchive(RecordedArchive& out) const {
  if (recordedState_ < 0) {
    recordedState_ = 0;
    recorded_ = {};
    // A plain open, not openFileForRead: a first open has no cache yet, and openFileForRead logs every miss.
    FsFile f = Storage.open((cachePath + FINGERPRINT_FILE).c_str());
    if (f) {
      uint32_t magic = 0;
      uint8_t body[RECORD_BODY_BYTES] = {};
      const int got = f.read(&magic, sizeof(magic)) == sizeof(magic) ? f.read(body, sizeof(body)) : 0;
      f.close();
      // Fields read with memcpy: the C3 faults on unaligned loads.
      if ((magic == FINGERPRINT_MAGIC || magic == FINGERPRINT_MAGIC_V2) && got >= 8) {
        memcpy(&recorded_.fingerprint, body, 8);
        recordedState_ = 1;
      }
      if (recordedState_ == 1 && magic == FINGERPRINT_MAGIC_V2 && got == static_cast<int>(sizeof(body))) {
        memcpy(&recorded_.fileSize, body + 8, 4);
        memcpy(&recorded_.centralDirOffset, body + 12, 4);
        memcpy(&recorded_.centralDirSize, body + 16, 4);
        memcpy(&recorded_.totalEntries, body + 20, 2);
        memcpy(&recorded_.modified, body + 22, 4);
        recorded_.hasEncryptionXml = (body[26] & RECORD_HAS_ENCRYPTION_XML) != 0;
        recorded_.hasArchiveFacts = (body[26] & RECORD_WHOLE_DIRECTORY) != 0;
      }
    }
  }
  if (recordedState_ != 1) return false;
  out = recorded_;
  return true;
}

bool Epub::readStoredFingerprint(uint64_t* out) const {
  RecordedArchive rec;
  if (!readRecordedArchive(rec)) return false;
  *out = rec.fingerprint;
  return true;
}

void Epub::loadArchiveDetails() const {
  if (zipDetails_.isSet) return;
  ZipFile zip(filepath);
  primeZip(zip);
  zip.loadDetails();
  adoptZipDetails(zip);
}

void Epub::writeStoredFingerprint(const uint64_t fp) const {
  loadArchiveDetails();
  RecordedArchive rec;
  rec.fingerprint = fp;
  rec.fileSize = zipDetails_.fileSize;
  rec.centralDirOffset = zipDetails_.centralDirOffset;
  rec.centralDirSize = zipDetails_.centralDirSize;
  rec.totalEntries = zipDetails_.totalEntries;
  rec.modified = zipDetails_.modified;
  const ZipFile::Lookup listed = encryptionManifest();
  rec.hasEncryptionXml = listed == ZipFile::Lookup::Found;
  // No EOCD, or no word about the encryption list, no facts: the record then holds the fingerprint alone, and every
  // open walks.
  rec.hasArchiveFacts = zipDetails_.isSet && listed != ZipFile::Lookup::Unreadable;
  const uint32_t magic = rec.hasArchiveFacts ? FINGERPRINT_MAGIC_V2 : FINGERPRINT_MAGIC;
  uint8_t body[RECORD_BODY_BYTES] = {};
  memcpy(body, &rec.fingerprint, 8);
  memcpy(body + 8, &rec.fileSize, 4);
  memcpy(body + 12, &rec.centralDirOffset, 4);
  memcpy(body + 16, &rec.centralDirSize, 4);
  memcpy(body + 20, &rec.totalEntries, 2);
  memcpy(body + 22, &rec.modified, 4);
  body[26] = RECORD_WHOLE_DIRECTORY | (rec.hasEncryptionXml ? RECORD_HAS_ENCRYPTION_XML : 0);
  FsFile f;
  if (!Storage.openFileForWrite("EBP", cachePath + FINGERPRINT_FILE, f)) {
    LOG_ERR("EBP", "Could not write fingerprint sidecar");
    return;
  }
  f.write(reinterpret_cast<const uint8_t*>(&magic), sizeof(magic));
  f.write(body, rec.hasArchiveFacts ? sizeof(body) : 8);
  f.close();
  recorded_ = rec;
  recordedState_ = 1;
}

bool Epub::archiveMatchesRecord(const RecordedArchive& rec) const {
  if (!rec.hasArchiveFacts) return false;
  loadArchiveDetails();
  return zipDetails_.isSet && zipDetails_.fileSize == rec.fileSize &&
         zipDetails_.centralDirOffset == rec.centralDirOffset && zipDetails_.centralDirSize == rec.centralDirSize &&
         zipDetails_.totalEntries == rec.totalEntries && zipDetails_.modified == rec.modified;
}

bool Epub::adoptRecordedFingerprint() const {
  // The walk reads the whole central directory to tell a different book dropped onto the same path from the one the
  // cache was built from. The archive's size, its central directory's offset, size and entry count (from the EOCD
  // record every open reads anyway) and its modify stamp tell the same apart unless a different book matches all five:
  // an edit that leaves every size as it was needs the stamp, which a copy from a computer changes. The noted package
  // documents (packageEntries_) are not made: a load() that builds looks them up instead.
  RecordedArchive rec;
  if (!readRecordedArchive(rec) || !archiveMatchesRecord(rec)) return false;
  zipFingerprint_ = rec.fingerprint;
  zipFingerprintValid_ = true;
  zipFingerprintComputed_ = true;
  if (hasEncryptionXml_ < 0) hasEncryptionXml_ = rec.hasEncryptionXml ? 1 : 0;
  return true;
}

bool Epub::clearCacheIfContentChanged() const {
  // The cache key is derived from the file path only, so identical path + different content would silently serve
  // a stale cache. fingerprint.bin pins the ZIP content fingerprint the cache was built from; a mismatch invalidates
  // what the cache dir holds of it (sections, CSS, thumbs, the book's fonts -- all derived from the old bytes). Where
  // the reader left the book, its bookmarks and its own settings stay, for the newer copy this most often is.
  if (txt_) {
    if (!BookMetadataCache::cacheExists(cachePath) || txt_->cacheIsCurrent()) return false;
    LOG_INF("EBP", "TXT changed at same path, rebuilding cache");
    clearCache(BookCache::Keep::ReadingState);
    return true;
  }
  uint64_t zipFp = 0;
  if (!computeZipFingerprint(&zipFp) || !BookMetadataCache::cacheExists(cachePath)) return false;
  RecordedArchive rec;
  if (!readRecordedArchive(rec)) {
    // Pre-fingerprint cache (created before this firmware): adopt the current
    // content instead of forcing every existing book through a full rebuild.
    writeStoredFingerprint(zipFp);
    return false;
  }
  if (rec.fingerprint == zipFp) {
    // The same content: a record without this archive's EOCD facts (one from before them, or the archive re-zipped
    // with the same content) takes them now, so the next open skips the walk.
    if (!archiveMatchesRecord(rec)) writeStoredFingerprint(zipFp);
    return false;
  }
  LOG_INF("EBP", "Book content changed at same path, rebuilding cache");
  clearCoverMetadataMemo();
  clearCache(BookCache::Keep::ReadingState);
  return true;
}

bool Epub::indexCachesCurrent(const bool skipLoadingCss) const {
  // The caches a first open builds, which load() builds again when one is missing or of another
  // version: the spine and TOC with each spine item's ZIP stat (book.bin, content.opf + TOC/NCX),
  // and the compiled stylesheets (css_rules.cache; css_bg.bin and css_fonts.bin are written with
  // it). A stale one used to count as built, and was rebuilt without the popup and the lent
  // framebuffer: the first open of every book after an update that bumped either version.
  // fingerprint.bin and toc.retry are needsFirstOpenIndexing()'s own; the book's embedded fonts
  // are examined apart (BookFonts::read() takes a stale fonts.bin for unexamined).
  // Without styles load() neither reads nor makes the stylesheets' cache. It counted all the same, so a book never
  // opened with styles showed the popup, and lent the framebuffer, at every open.
  return BookMetadataCache::cacheIsCurrent(cachePath) && (skipLoadingCss || CssParser(cachePath).cacheIsCurrent());
}

bool Epub::needsFirstOpenIndexing(const bool skipLoadingCss) const {
  // A cache missing or stale -> load() rebuilds it.
  if (!indexCachesCurrent(skipLoadingCss)) return true;
  // Book content changed at the same path -> load() wipes the cache and rebuilds.
  uint64_t zipFp = 0, storedFp = 0;
  if (txt_) return !txt_->cacheIsCurrent();
  if (computeZipFingerprint(&zipFp) && readStoredFingerprint(&storedFp) && storedFp != zipFp) return true;
  // An earlier build lost the TOC -> the reader's load() rebuilds to retry it.
  if (lostTocRetryDue()) return true;
  return false;
}

void Epub::loadImageManifest() {
  // Return immediately if already loaded (e.g. during this same session).
  if (imageManifest && imageManifest->isLoaded()) return;

  imageManifest.reset(new (std::nothrow) EpubImageManifest());
  if (!imageManifest) {
    LOG_ERR("EBP", "Failed to alloc EpubImageManifest");
    return;
  }
  // Loads images.bin if present, else starts an empty cache. Either way the manifest fills
  // incrementally via resolve() as section indexing first encounters each image, so
  // there is no up-front whole-book header scan.
  imageManifest->load(cachePath);
}

bool Epub::discoverCssFilesFromZip() {
  if (!bookMetadataCache || !bookMetadataCache->isLoaded()) {
    LOG_ERR("EBP", "Cannot discover CSS from ZIP because book metadata cache is not loaded");
    return true;
  }

  // Use streamCentralDirectoryNames (a 4 KB read window and a fixed 256-byte name buffer)
  // instead of loadAllFileStatSlims(). The old path built a full unordered_map of every
  // ZIP entry — on EPUBs with 3000+ entries this consumed ~200 KB and crashed.
  ZipFile zf(filepath);
  primeZip(zf);

  const size_t lastSlash = contentBasePath.find_last_of('/');
  const std::string opfDir = (lastSlash != std::string::npos) ? contentBasePath.substr(0, lastSlash + 1) : "";

  const auto consider = [&](const std::string_view filePath) {
    if (!opfDir.empty() && filePath.find(opfDir) != 0) return;
    if (FsHelpers::hasCssExtension(filePath)) {
      // One of the manifest's too when its name has its escapes in the archive: read once, not twice.
      if (std::none_of(cssFiles.begin(), cssFiles.end(), [&](const std::string& listed) {
            return listed == filePath || ZipFile::isEscapedName(filePath, listed);
          })) {
        LOG_DBG("EBP", "Discovered CSS file via ZIP enumeration: %.*s", (int)filePath.size(), filePath.data());
        cssFiles.push_back(std::string{filePath});
      }
    }
  };
  // The fingerprint walk noted every stylesheet unless it ran out of room: no walk of our own.
  if (packageEntries_ && !packageEntries_->overflowed()) {
    for (size_t i = 0; i < packageEntries_->size(); i++) consider(packageEntries_->name(i));
    return true;
  }
  if (zf.streamCentralDirectoryNames(consider)) return true;
  LOG_ERR("EBP", "Failed to stream ZIP central directory for CSS discovery");
  return false;
}

// What has to be free to compile a stylesheet: the parser's state, the card's buffers and a reserve.
static constexpr size_t CSS_PARSE_BASE_HEAP_BYTES = 24 * 1024;
// And to compile a long one whole: with the longest inflate ring on the heap. More than the rules take, all
// CssParser::MAX_RULES of them (38 KB, see CSS_COMPILE_HEAP_LEFT).
static constexpr size_t LONG_CSS_HEAP_BYTES = CSS_PARSE_BASE_HEAP_BYTES + 32 * 1024;

bool Epub::compileStylesheet(const std::string& cssPath, const std::optional<size_t> size,
                             const CssParser::SheetPlace* const place, const char*& lost) const {
  LOG_DBG("EBP", "Parsing CSS file: %s", cssPath.c_str());

  // The stylesheet's size is not in it, but for the inflate ring it is read through, 32 KB at most, where no lent
  // region takes that. The parse goes through fixed buffers and stages the rules in a file on the card, and before it
  // takes the 20 bytes it holds a rule (CssParser::stagedRules_) it asks the heap itself. With the size added, a
  // stylesheet of 40 KB was skipped at every open of an X3, which has 65 KB free at a first one.
  const size_t ringOnHeap = size.has_value() && !hostsStreamRead(loadScratch_) ? InflateReader::ringSizeFor(*size) : 0;
  const uint32_t freeHeap = ESP.getFreeHeap();
  const size_t neededHeap = CSS_PARSE_BASE_HEAP_BYTES + ringOnHeap;
  if (freeHeap < neededHeap) {
    LOG_ERR("EBP", "Insufficient heap for CSS parsing (%u bytes free, need %zu), skipping: %s", freeHeap, neededHeap,
            cssPath.c_str());
    lost = "stylesheet skipped on low heap";
    return true;
  }

  // Extract CSS file to temp location. A read that fails is tried once more: a card fails one now and then, and what
  // these rules leave out stays out of the book.
  const auto tmpCssPath = getCachePath() + "/.tmp.css";
  FsFile tempCssFile;
  bool created = false;
  bool extracted = false;
  for (int attempt = 0; attempt < 2 && !extracted; attempt++) {
    created = Storage.openFileForWrite("EBP", tmpCssPath, tempCssFile);
    if (!created) break;
    extracted = readItemContentsToStream(cssPath, tempCssFile, 1024);
    tempCssFile.close();
  }
  if (!extracted) {
    LOG_ERR("EBP", "Could not %s: %s", created ? "read CSS file" : "create temp file for", cssPath.c_str());
    Storage.remove(tmpCssPath.c_str());
    if (!created) {
      lost = "no temp file for a stylesheet";
    } else if (ringOnHeap > 0 && !heapHasBlockFor(1024 + ringOnHeap)) {
      lost = "no memory to read a stylesheet";
    }
    // Else it is damaged or missing in the book, at this open and at every other.
    return true;
  }

  // Parse the CSS file
  if (!Storage.openFileForRead("EBP", tmpCssPath, tempCssFile)) {
    LOG_ERR("EBP", "Could not open temp CSS file for reading");
    Storage.remove(tmpCssPath.c_str());
    lost = "temp file of a stylesheet does not open";
    return true;
  }
  cssParser->setStylesheetPath(cssPath, place);  // its url()s resolve against its own directory
  const bool compiledOk = cssParser->appendCompiledFromStream(tempCssFile);
  tempCssFile.close();
  Storage.remove(tmpCssPath.c_str());
  if (!compiledOk) {
    // Once the compile pipeline fails (the card, or no memory for a rule) it stays failed for the
    // rest of this session — endCacheCompile() will discard everything below — so parsing
    // further stylesheets is pure wasted SD I/O.
    LOG_ERR("EBP", "Failed to compile CSS file: %s, aborting CSS compile", cssPath.c_str());
  }
  return compiledOk;
}

void Epub::parseCssFiles(const bool allNamed) const {
  // A longer stylesheet (uncompressed) is read after the others. A book has room for CssParser::MAX_RULES, and a long
  // sheet can be one no chapter uses: a publisher's home page's, 250 KB of rules (crosspoint-reader PR #952). Its rules
  // keep the place it has in the book, so what a chapter that links it resolves to does not depend on its length.
  constexpr size_t LONG_CSS_BYTES = 128 * 1024;

  if (cssFiles.empty()) {
    LOG_DBG("EBP", "No CSS files to parse, but CssParser created for inline styles");
  }

  LOG_DBG("EBP", "CSS files to parse: %zu", cssFiles.size());

  // See if we have a cached version of the CSS rules
  if (cssParser->cacheIsCurrent()) {
    LOG_DBG("EBP", "CSS cache exists, skipping parseCssFiles");
    return;
  }
  cssParser->deleteCache();     // one of another version: the rules, backgrounds and font faces compile again
  BodySize::forget(cachePath);  // measured under the old rules: the next open measures the book again

  // No cache yet - parse CSS files
  if (!cssParser->beginCacheCompile()) {
    LOG_ERR("EBP", "Failed to start CSS compile pipeline");
    return;
  }

  // Why a stylesheet the book has is not in the rules, when that is.
  const char* lost = allNamed ? nullptr : "the card did not give every name in the archive";
  struct LongSheet {
    const std::string* path = nullptr;
    size_t size = 0;
    CssParser::SheetPlace place;
  };
  std::array<LongSheet, CssParser::MAX_KEPT_PLACES> longSheets;  // one more than these is read where it stands
  size_t longCount = 0;
  bool compiling = true;
  for (const auto& cssPath : cssFiles) {
    size_t size = 0;
    const ZipFile::Lookup listed = lookUpItem(cssPath, &size);
    if (listed == ZipFile::Lookup::Unreadable) {
      LOG_ERR("EBP", "The card did not give the archive's directory for %s", cssPath.c_str());
      lost = "the card did not give a stylesheet's entry";
      continue;
    }
    const bool inArchive = listed == ZipFile::Lookup::Found;
    if (inArchive && size > LONG_CSS_BYTES && longCount < longSheets.size()) {
      longSheets[longCount++] = {&cssPath, size, cssParser->keepPlaceForStylesheet(cssPath)};
      continue;
    }
    compiling = compileStylesheet(cssPath, inArchive ? std::optional<size_t>(size) : std::nullopt, nullptr, lost);
    if (!compiling) break;
  }
  // One of these that is lost costs the book no style of the others: the cache is written without it, or with what was
  // read of it, and the next open with the memory for it compiles again (Epub::load).
  for (size_t i = 0; i < longCount && compiling && !cssParser->lateSheetCut(); i++) {
    const LongSheet& sheet = longSheets[i];
    LOG_INF("EBP", "Long stylesheet, %zu bytes, read after the others: %s", sheet.size, sheet.path->c_str());
    const char* longLost = nullptr;
    compiling = compileStylesheet(*sheet.path, sheet.size, &sheet.place, longLost);
    if (longLost != nullptr) {
      LOG_ERR("EBP", "Going on without it: %s", longLost);
      cssParser->cutLateSheet();
    }
  }

  // A stylesheet lost to low heap or to the card must NOT produce a persisted cache: an incomplete (or
  // empty) index loads as valid on every later open — hasCache() then short-circuits the
  // re-parse — so one low-heap open would permanently strip the book's styles (observed
  // on-device). Abort instead; with no cache on disk the next open re-parses, and that
  // missing-cache path also invalidates the section caches built unstyled this session.
  // So does a sheet table the heap refused its growth: written empty, it loaded as valid too, and
  // every chapter resolved against every stylesheet for as long as the cache lasted (#843).
  if (lost == nullptr && cssParser->sheetTableLostToHeap()) lost = "sheet table lost on low heap";
  if (lost != nullptr) {
    cssParser->abortCacheCompile();
    LOG_ERR("EBP", "CSS cache not persisted (%s); will re-parse on next open", lost);
    cssParser->clear();
    return;
  }

  // Finalize compact cache for next time.
  if (!cssParser->endCacheCompile(loadScratch_)) {
    LOG_ERR("EBP", "Failed to finalize CSS rules cache");
  }

  LOG_DBG("EBP", "Loaded %zu CSS style rules from %zu files", cssParser->ruleCount(), cssFiles.size());
  cssParser->clear();
}

// load in the meta data for the epub file
bool Epub::load(const bool buildIfMissing, const bool skipLoadingCss, BuildArena* scratch) {
  LOG_DBG("EBP", "Loading ePub: %s", filepath.c_str());
  if (isTextFile(format()) && !txt_) return false;  // no memory for it; logged
  // The lent region serves every stream read below; cleared on every way out of this function.
  struct ScratchScope {
    BuildArena*& slot;
    ~ScratchScope() { slot = nullptr; }
  } scratchScope{loadScratch_};
  loadScratch_ = (scratch != nullptr && scratch->valid()) ? scratch : nullptr;
  // The package documents the fingerprint walk noted serve this load only.
  struct PackageEntriesScope {
    std::unique_ptr<ZipFile::KnownEntries>& entries;
    ~PackageEntriesScope() { entries.reset(); }
  } packageEntriesScope{packageEntries_};
  // Nor do the paths content.opf names outlive it: only the steps below read them, and the reader keeps this object as
  // long as the book is open. After a first open they lay between what stays and split the free heap.
  // From crosspoint-reader PR #4954.
  struct PackagePathsScope {
    Epub& epub;
    ~PackagePathsScope() {
      std::string().swap(epub.tocNcxItem);
      std::string().swap(epub.tocNavItem);
      std::string().swap(epub.pageMapItem);
      std::vector<std::string>().swap(epub.cssFiles);
    }
  } packagePathsScope{*this};
  tocReliability = TocReliability::Unknown;

  // Initialize spine/TOC cache
  bookMetadataCache.reset(new BookMetadataCache(cachePath));
  forgetMetadataMemos();
  // Always create CssParser - needed for inline style parsing even without CSS files
  cssParser.reset(new CssParser(cachePath));

  clearCacheIfContentChanged();
  // Before anything reads the archive: a protected book's reads decrypt from here on.
  if (!openProtection(buildIfMissing)) {
    LOG_ERR("EBP", "Protected book cannot be read: %s", filepath.c_str());
    return false;
  }

  // An earlier build lost the TOC: rebuild rather than reuse its book.bin, which has no room to
  // take the TOC in afterwards. Only on the reader's open (see setLostTocRetryEnabled()).
  const bool retryLostToc = buildIfMissing && lostTocRetryEnabled_ && lostTocRetryDue();

  // Try to load existing cache first
  if (!retryLostToc && bookMetadataCache->load()) {
    if (!skipLoadingCss) {
      // Rebuild CSS cache when missing or when cache version changed (loadFromCache removes stale file). One whose
      // rules there is no memory for right now is good: it stays, with the chapters laid out by it, and is asked for
      // again by the next build.
      const bool cached = cssParser->hasCache();
      const bool loaded = cached && cssParser->loadFromCache(CssParser::LateRules::WhenNeeded);
      const bool usable = loaded || (cached && cssParser->rulesRefused());
      // Or when a long stylesheet found no memory at the last compile, and there is enough for it now: by the figure
      // compileStylesheet goes by. With an S3's PSRAM in it the one more compile was spent where that then refused.
      const bool again = loaded && cssParser->lateSheetToRetry() && ESP.getFreeHeap() >= LONG_CSS_HEAP_BYTES;
      cssParser->clearSheetScope();
      if (!usable || again) {
        LOG_DBG("EBP", "CSS rules cache %s, attempting to parse CSS files",
                again ? "without a long stylesheet" : "missing or stale");
        cssParser->deleteCache();
        if (again) cssParser->retryLateSheet();

        bool sheetsKnown = true;
        bool allNamed = true;
        if (txt_) {
          // No stylesheet: the empty cache below says so, as for an EPUB without one.
        } else if (!parseContentOpf(bookMetadataCache->coreMetadata, OpfCacheMode::Disabled) &&
                   !parseContentOpf(bookMetadataCache->coreMetadata, OpfCacheMode::Disabled)) {
          // It was read when book.bin was made, so this is the card or the memory. The book opens without its styles;
          // a cache of no rules, saved, would leave them out at every later open too.
          LOG_ERR("EBP", "Could not read content.opf for the stylesheets; the next open tries again");
          sheetsKnown = false;
        } else {
          // Handle case where CSS files are not listed in OPF manifest
          // but are still referenced by HTML files - discover and parse them too
          allNamed = discoverCssFilesFromZip();
        }
        std::string().swap(bookMetadataCache->coreMetadata.description);  // read here for the stylesheets alone
        if (sheetsKnown) {
          parseCssFiles(allNamed);
          // Invalidate section caches so they are rebuilt with the new CSS. Not when the stylesheets did not compile
          // again, too long for this board's memory: nothing is new, and each open laid every chapter out again.
          if (cssParser->hasCache()) removeSpineCaches();
        }
      }
    }
    applyMetadataSidecar();
    LOG_DBG("EBP", "Loaded ePub: %s", filepath.c_str());
    return true;
  }

  // If we didn't load from cache above and we aren't allowed to build, fail now
  if (!buildIfMissing) {
    return false;
  }

  // Cache doesn't exist or is invalid, build it
  if (retryLostToc) {
    LOG_INF("EBP", "Rebuilding spine/TOC cache to retry a TOC an earlier build lost");
  } else {
    LOG_DBG("EBP", "Cache not found, building spine/TOC cache");
  }
  setupCacheDir();
  if (txt_) {
    if (!buildFromTxt()) return false;
    parseCssFiles(true);  // none: the empty cache, without which every open would count as the first
    removeSpineCaches();
    applyMetadataSidecar();
    LOG_DBG("EBP", "Loaded ePub: %s", filepath.c_str());
    return true;
  }

  // A retry is counted before it starts, so one that fails or takes the device down still uses
  // up an attempt.
  const uint8_t tocLossesBefore = readTocLossCount();
  const auto tocLossesAfter = static_cast<uint8_t>(std::min(tocLossesBefore + 1, 255));
  if (retryLostToc) writeTocLossCount(tocLossesAfter);

  const uint32_t indexingStart = millis();

  archiveUnread_ = false;
  // Begin building cache - stream entries to disk immediately
  if (!bookMetadataCache->beginWrite()) {
    LOG_ERR("EBP", "Could not begin writing cache");
    return false;
  }

  // OPF Pass
  const uint32_t opfStart = millis();
  BookMetadataCache::BookMetadata bookMetadata;
  if (!bookMetadataCache->beginContentOpfPass()) {
    LOG_ERR("EBP", "Could not begin writing content.opf pass");
    return false;
  }
  if (!parseContentOpf(bookMetadata, OpfCacheMode::Enabled)) {
    LOG_ERR("EBP", "Could not parse content.opf");
    return false;
  }
  if (!bookMetadataCache->endContentOpfPass()) {
    LOG_ERR("EBP", "Could not end writing content.opf pass");
    return false;
  }
  LOG_DBG("EBP", "OPF pass completed in %lu ms", millis() - opfStart);
  // Shares of a big book's build, as the X3 times them: OPF, TOC, book.bin, then the stylesheets.
  reportBuildProgress(35);

  // TOC Pass - try EPUB 3 nav first, fall back to NCX
  const uint32_t tocStart = millis();
  if (!bookMetadataCache->beginTocPass(loadScratch_)) {
    LOG_ERR("EBP", "Could not begin writing toc pass");
    return false;
  }

  bool tocParsed = false;
  bool navAttempted = false;

  // Try EPUB 3 nav document first (preferred)
  if (!tocNavItem.empty()) {
    navAttempted = true;
    LOG_DBG("EBP", "Attempting to parse EPUB 3 nav document");
    tocParsed = parseTocNavFile();
  }

  // Fall back to NCX if nav parsing failed or wasn't available, or if the nav parsed but is sparse.
  // Converted books (e.g. Amazon exports) often pair a coarse EPUB 3 nav (parts and front matter
  // only) with an NCX carrying the full chapter list. A parsed nav whose spine-mapped entries cover
  // less than half the spine gives the NCX a chance, and the source with more mapped entries wins.
  // Raw counts would let a stale NCX full of hrefs that no longer resolve out-count a smaller,
  // working nav (see TocFallbackPolicy.h). Each re-parse starts from an empty TOC temp file, so the
  // loser's entries are discarded rather than appended to. Ported from crosspoint-reader PR #2603
  // (Ryan Jarvis, @Cabalist).
  const int navCount = bookMetadataCache->getTocCount();
  (void)navCount;  // only read by LOG_DBG, which compiles out at lower log levels
  const int navMappedCount = bookMetadataCache->getTocMappedCount();
  const int spineItemCount = bookMetadataCache->getSpineCount();
  const bool navSparse = toc_fallback::navIsSparse(tocParsed, navMappedCount, spineItemCount);
  if ((!tocParsed || navSparse) && !tocNcxItem.empty()) {
    if (navAttempted && !bookMetadataCache->resetTocPassOutput()) {
      LOG_ERR("EBP", "Could not reset TOC temp output before NCX fallback");
      return false;
    }
    if (navSparse) {
      LOG_DBG("EBP", "Nav TOC sparse (%d/%d entries mapped for %d spine items), trying NCX", navMappedCount, navCount,
              spineItemCount);
    } else {
      LOG_DBG("EBP", "Falling back to NCX TOC");
    }
    // A page list of the nav's stays: an NCX tried against a parsed nav must not replace or remove
    // its pagelist.bin.
    const bool navHasPageList = tocParsed && Storage.exists((getCachePath() + "/pagelist.bin").c_str());
    const bool ncxParsed = parseTocNcxFile(/*writePageList=*/!navHasPageList);
    const int ncxMappedCount = bookMetadataCache->getTocMappedCount();
    if (toc_fallback::shouldAdoptNcx(tocParsed, navMappedCount, ncxParsed, ncxMappedCount)) {
      if (tocParsed) {
        LOG_DBG("EBP", "NCX TOC adopted (%d/%d entries mapped)", ncxMappedCount, bookMetadataCache->getTocCount());
      }
      tocParsed = true;
    } else if (tocParsed) {
      // The NCX failed or mapped no more entries: parse the nav again to restore its entries.
      LOG_DBG("EBP", "Keeping nav TOC (%d/%d entries mapped)", navMappedCount, navCount);
      if (!bookMetadataCache->resetTocPassOutput()) {
        LOG_ERR("EBP", "Could not reset TOC temp output to restore the nav TOC");
        return false;
      }
      // The page list stays, the nav's of the first time or the NCX's where the nav has none.
      tocParsed = parseTocNavFile(/*writePageList=*/false);
    }
  }

  if (!tocParsed) {
    LOG_ERR("EBP", "Warning: Could not parse any TOC format");
    // Continue anyway - book will work without TOC
  }

  // Recorded before book.bin is written, so no book.bin without its TOC outlives the build
  // unrecorded. A book that declares no TOC has nothing to lose.
  const bool tocLost = !tocParsed && (!tocNavItem.empty() || !tocNcxItem.empty());
  bool lossCounted = retryLostToc;
  const auto countLoss = [&] {
    if (!lossCounted) writeTocLossCount(tocLossesAfter);
    lossCounted = true;
  };
  if (tocLost) countLoss();

  // EPUB 2.01 page-map.xml — only parse if neither NCX <pageList> nor nav page-list
  // wrote a pagelist.bin already (so an explicit NCX/nav printed-page list always wins).
  if (!pageMapItem.empty()) {
    const auto pageListPath = getCachePath() + "/pagelist.bin";
    if (!Storage.exists(pageListPath.c_str())) {
      parsePageMapFile();
    }
  }

  if (!bookMetadataCache->endTocPass()) {
    LOG_ERR("EBP", "Could not end writing toc pass");
    return false;
  }
  LOG_DBG("EBP", "TOC pass completed in %lu ms", millis() - tocStart);
  reportBuildProgress(65);

  // Close the cache files
  if (!bookMetadataCache->endWrite()) {
    LOG_ERR("EBP", "Could not end writing cache");
    return false;
  }

  // Build final book.bin. Its spine size lookup takes its table from the lent region, which no
  // stream read holds at this point.
  const uint32_t buildStart = millis();
  if (!bookMetadataCache->buildBookBin(filepath, bookMetadata, loadScratch_)) {
    LOG_ERR("EBP", "Could not update mappings and sizes");
    return false;
  }
  LOG_DBG("EBP", "buildBookBin completed in %lu ms", millis() - buildStart);
  if (archiveUnread_ || bookMetadataCache->spineSizesUnread()) {
    LOG_ERR("EBP", "The card did not give the archive's whole directory; the index is built again at the next open");
    countLoss();
  } else if (!tocLost && tocLossesBefore > 0) {
    Storage.remove((cachePath + TOC_RETRY_FILE).c_str());
    tocLossCount_ = 0;
  }
  reportBuildProgress(85);
  LOG_DBG("EBP", "Total indexing completed in %lu ms", millis() - indexingStart);

  if (!bookMetadataCache->cleanupTmpFiles()) {
    LOG_DBG("EBP", "Could not cleanup tmp files - ignoring");
  }

  // Reload the cache from disk so it's in the correct state
  bookMetadataCache.reset(new BookMetadataCache(cachePath));
  forgetMetadataMemos();
  if (!bookMetadataCache->load()) {
    LOG_ERR("EBP", "Failed to reload cache after writing");
    return false;
  }

  if (!skipLoadingCss) {
    // Handle case where CSS files are not listed in OPF manifest
    // but are still referenced by HTML files - discover and parse them too
    const bool allNamed = discoverCssFilesFromZip();
    // Parse CSS files after cache reload
    parseCssFiles(allNamed);
  }
  // Sections laid out before this build are stale when the CSS was just recompiled, or when a
  // retry got the TOC back: its anchors start new pages, which also changes the page counts
  // pages.bin recorded while the book was read without it.
  const bool tocRecovered = retryLostToc && !tocLost;
  if (!skipLoadingCss || tocRecovered) removeSpineCaches();
  if (tocRecovered) SpinePageIndex::discard(cachePath);

  // Pin the content this cache was built from (see clearCacheIfContentChanged()).
  if (uint64_t zipFp = 0; computeZipFingerprint(&zipFp)) writeStoredFingerprint(zipFp);

  applyMetadataSidecar();
  LOG_DBG("EBP", "Loaded ePub: %s", filepath.c_str());
  return true;
}

bool Epub::buildFromTxt() {
  if (!txt_->index(*bookMetadataCache, loadScratch_, buildProgress_, buildProgressCtx_)) return false;
  bookMetadataCache.reset(new BookMetadataCache(cachePath));
  forgetMetadataMemos();
  if (!bookMetadataCache->load()) {
    LOG_ERR("EBP", "Failed to reload cache after writing");
    return false;
  }
  return true;
}

static_assert(SidecarFiles::kMetadataStampBytes >= Epub::MAX_METADATA_SIDECAR_BYTES,
              "the recent-books staleness stamp must hash every sidecar byte applyMetadataSidecar() reads");

// Calibre writes an OPF beside each exported book. Where one sits next to the
// EPUB it is authoritative for that book's descriptive metadata, so a user can
// correct a title, author or series without rewriting the book - the same rule
// the cover sidecar already follows.
//
// Only the descriptive fields are taken. coverItemHref and textReferenceHref
// are zip-internal paths that a sidecar cannot meaningfully supply, and covers
// have their own sidecar already. Empty sidecar fields are skipped, so a
// partial sidecar cannot blank out good embedded metadata.
void Epub::applyMetadataSidecar() const {
  if (!bookMetadataCache) return;
  MetadataSidecarFields sidecar;
  if (MetadataSidecar::read(filepath, sidecar) != MetadataSidecar::Result::Read) return;

  auto& md = bookMetadataCache->coreMetadata;
  if (!sidecar.title.empty()) md.title = sidecar.title;
  if (!sidecar.author.empty()) md.author = sidecar.author;
  MetadataSidecar::overlayPrimaryAuthor(sidecar, md.primaryAuthor, md.authorSort);
  if (!sidecar.language.empty()) md.language = sidecar.language;
  if (!sidecar.series.empty()) md.series = sidecar.series;
  if (!sidecar.seriesIndex.empty()) md.seriesIndex = sidecar.seriesIndex;
  // The description is read when it is asked for (getDescription()).
  if (!sidecar.isbn.empty()) md.isbn = sidecar.isbn;
  if (!sidecar.asin.empty()) md.asin = sidecar.asin;
  LOG_DBG("EBP", "Applied metadata sidecar for %s", filepath.c_str());
}

// One-entry memo for loadForCover().
//
// loadForCover() re-parses content.opf whenever book.bin is absent, and the home screen asks the
// SAME book for cover metadata three to five times in a row: once to try the thumb, once to check
// whether cover.img is cached, once to start the extract session, then once more per thumb size.
// Device-measured on X4, one Cyrillic book paid 5 x 301 ms and a five-book carousel spent ~3.3 s
// re-deriving answers it had just computed.
//
// One entry is all it takes, because those repeats are consecutive. Keyed by path AND file size,
// so a book replaced under the same name cannot serve a stale cover. Cleared by
// clearCoverMetadataMemo() when the burst ends; until then it is simply replaced as the carousel
// moves on, so at most one book's metadata is ever held.
namespace {
struct CoverMetadataMemo {
  std::string path;
  uint32_t size = 0;
  BookMetadataCache::BookMetadata meta;
  bool valid = false;
  // Whether the cover entry is STORED, and where. -1 = not yet asked. Memoized alongside the
  // metadata because answering it costs a central-directory scan, and the thumbnail path asks
  // once per size per attempt -- allocation churn immediately before the cover extract session
  // needs a large contiguous chunk, which is the last place to be fragmenting the heap.
  int8_t stored = -1;
  uint32_t storedOffset = 0;
  uint32_t storedSize = 0;
};
CoverMetadataMemo g_coverMemo;

// 0 when the book cannot be opened, which disables the memo for that call rather than risking a
// match on an unknown size.
uint32_t coverMemoKeySize(const std::string& path) {
  FsFile f;
  if (!Storage.openFileForRead("EBP", path, f)) return 0;
  const uint32_t size = static_cast<uint32_t>(f.size());
  f.close();
  return size;
}
}  // namespace

void Epub::clearCoverMetadataMemo() { g_coverMemo = CoverMetadataMemo{}; }

bool Epub::loadForCover(BuildArena* scratch) {
  // A TXT's cover is the picture beside it, which Txt finds.
  coverKnownAbsent_ = txt_ != nullptr;
  if (txt_) return false;
  struct ScratchScope {
    BuildArena*& slot;
    ~ScratchScope() { slot = nullptr; }
  } scratchScope{loadScratch_};
  loadScratch_ = (scratch != nullptr && scratch->valid()) ? scratch : nullptr;
  attachKnownProtection();
  // Cover-only load: get coverItemHref WITHOUT building the spine/TOC book.bin (which, on a huge
  // book, is both slow and the site of the large manifest-index build). Used by RecentBooks / Home
  // cover thumbnails so showing a thumbnail never triggers a full-book parse.
  bookMetadataCache.reset(new BookMetadataCache(cachePath));
  forgetMetadataMemos();
  cssParser.reset(new CssParser(cachePath));  // constructed for API symmetry; not parsed here

  // Invalidate stale book.bin/cover/thumbs if the EPUB was externally overwritten at the same path
  // before falling into the book.bin fast path. Zero ZIP I/O when no book.bin exists yet.
  if (BookMetadataCache::cacheExists(cachePath)) clearCacheIfContentChanged();

  // Fast path: a book.bin already exists — it carries coverItemHref, no OPF parse needed.
  if (bookMetadataCache->load()) {
    applyMetadataSidecar();
    return true;
  }

  // Second fast path: this book's OPF was parsed moments ago (see the memo note above).
  const uint32_t memoKey = coverMemoKeySize(filepath);
  if (memoKey != 0 && g_coverMemo.valid && g_coverMemo.size == memoKey && g_coverMemo.path == filepath) {
    bookMetadataCache->coreMetadata = g_coverMemo.meta;
    if (bookMetadataCache->coreMetadata.coverItemHref.empty()) {
      coverKnownAbsent_ = true;
      return false;
    }
    bookMetadataCache->markCoverMetadataLoaded();
    applyMetadataSidecar();
    return true;
  }

  // No cache: metadata-only OPF parse. OpfCacheMode::Disabled passes a null cache to ContentOpfParser,
  // so NO manifest item index / .items.bin / spine cache is built — only title/author/coverItemHref
  // are extracted. This is the whole point: a 1732-spine book contributes no giant index here.
  if (!parseContentOpf(bookMetadataCache->coreMetadata, OpfCacheMode::Disabled)) {
    LOG_INF("EBP", "loadForCover: content.opf parse failed for %s", filepath.c_str());
    return false;  // deliberately not memoized: a failed parse may be transient
  }
  // Memoized even when there is no cover: "this book has none" is exactly the answer the next
  // three calls would otherwise re-parse the OPF to rediscover.
  if (memoKey != 0) {
    // A fresh entry, not the old one edited: the stored-cover answer (stored / storedOffset /
    // storedSize) belongs to the book it was asked for. Keeping it handed this book the previous
    // book's cover location -- decoded at that offset in THIS file, rejected as an unsupported
    // image, and recorded as a book without a cover for good.
    g_coverMemo = CoverMetadataMemo{};
    g_coverMemo.path = filepath;
    g_coverMemo.size = memoKey;
    std::string().swap(bookMetadataCache->coreMetadata.description);  // no cover needs it
    g_coverMemo.meta = bookMetadataCache->coreMetadata;
    g_coverMemo.valid = true;
  }
  if (bookMetadataCache->coreMetadata.coverItemHref.empty()) {
    coverKnownAbsent_ = true;
    return false;  // no discoverable cover — caller shows a placeholder
  }
  // Mark loaded so ensureCoverImageCached()'s isLoaded() gate passes. Spine/TOC stay empty — the
  // caller uses only the cover path (documented on loadForCover / markCoverMetadataLoaded).
  bookMetadataCache->markCoverMetadataLoaded();
  applyMetadataSidecar();
  return true;
}

bool Epub::loadForMetadata(BuildArena* scratch, const bool useBookBin) {
  // Metadata-only load: see the header for why this exists (issue #104 — the series-sequel scan used
  // to full-load every EPUB in the folder). Structured exactly like loadForCover(); the only
  // difference is which field the caller goes on to read, so neither marks the other's data valid.
  struct ScratchScope {
    BuildArena*& slot;
    ~ScratchScope() { slot = nullptr; }
  } scratchScope{loadScratch_};
  loadScratch_ = (scratch != nullptr && scratch->valid()) ? scratch : nullptr;
  attachKnownProtection();
  bookMetadataCache.reset(new BookMetadataCache(cachePath));
  forgetMetadataMemos();
  cssParser.reset(new CssParser(cachePath));  // constructed for API symmetry; not parsed here

  // Invalidate stale book.bin/details/thumbs if the book was externally overwritten at the same path.
  if (BookMetadataCache::cacheExists(cachePath)) clearCacheIfContentChanged();

  // Fast path: an existing book.bin already carries title/author/series, no OPF parse needed --
  // unless the caller wants what book.bin does not keep (the primary author and its file-as).
  if (useBookBin && bookMetadataCache->load()) {
    applyMetadataSidecar();
    return true;
  }

  // No cache: metadata-only OPF parse. OpfCacheMode::Disabled passes a null cache to
  // ContentOpfParser, so no manifest item index / .items.bin / spine cache is built.
  if (txt_) {
    bookMetadataCache->coreMetadata.title = TextBook::titleOf(filepath);
  } else if (!parseContentOpf(bookMetadataCache->coreMetadata, OpfCacheMode::Disabled)) {
    LOG_INF("EBP", "loadForMetadata: content.opf parse failed for %s", filepath.c_str());
    return false;
  }
  // Mark loaded for API symmetry with loadForCover(); spine/TOC stay empty and must not be used.
  bookMetadataCache->markCoverMetadataLoaded();
  applyMetadataSidecar();
  return true;
}

bool Epub::clearCache(const BookCache::Keep keep, const bool preserveThumbs) const {
  // The book's protection holds its manifest open, and the manifest goes with the cache.
  book_protection::closeBook(filepath);
  // The sidecars as read are forgotten, whatever the clear keeps of them: read again when asked.
  recordedState_ = -1;
  tocLossCount_ = -1;
  // preserveThumbs keeps the thumbnail and cover BMPs and the cached raw cover image, so that Home
  // does not have to make them again (a ZIP inflate and an image conversion).
  if (!BookCache::clear(cachePath, keep, preserveThumbs)) {
    LOG_ERR("EPB", "Failed to clear cache");
    return false;
  }
  LOG_DBG("EPB", "Cache cleared successfully");
  return true;
}

void Epub::setupCacheDir() const {
  if (Storage.exists(cachePath.c_str())) {
    return;
  }

  Storage.mkdir(cachePath.c_str());
}

const std::string& Epub::getCachePath() const { return cachePath; }

std::string Epub::spineCacheRoot(const std::string& cachePath) { return cachePath + "/spines"; }

std::string Epub::spineCacheDir(const std::string& cachePath, const int spineIndex) {
  return spineCacheRoot(cachePath) + "/" + std::to_string(spineIndex / SPINE_CACHE_BUCKET_SIZE);
}

void Epub::removeSpineCaches() const {
  Storage.removeDir(spineCacheRoot(cachePath).c_str());
  // Nothing reads the old flat layout any more; it only goes when the caches are invalidated or
  // cleared anyway, rather than as a migration on book open: removing a directory deletes each
  // entry by path, which re-scans it every time and is quadratic in its size.
  const std::string legacy = cachePath + "/sections";
  if (Storage.exists(legacy.c_str())) {
    Storage.removeDir(legacy.c_str());
  }
}

const std::string& Epub::getPath() const { return filepath; }

const std::string& Epub::getTitle() const {
  static std::string blank;
  if (!bookMetadataCache || !bookMetadataCache->isLoaded()) {
    return blank;
  }

  return bookMetadataCache->coreMetadata.title;
}

const std::string& Epub::getAuthor() const {
  static std::string blank;
  if (!bookMetadataCache || !bookMetadataCache->isLoaded()) {
    return blank;
  }

  return bookMetadataCache->coreMetadata.author;
}

const std::string& Epub::getPrimaryAuthor() const {
  static std::string blank;
  if (!bookMetadataCache || !bookMetadataCache->isLoaded()) {
    return blank;
  }
  return bookMetadataCache->coreMetadata.primaryAuthor;
}

const std::string& Epub::getIsbn() const {
  static std::string blank;
  if (!bookMetadataCache || !bookMetadataCache->isLoaded()) {
    return blank;
  }
  return bookMetadataCache->coreMetadata.isbn;
}

const std::string& Epub::getAsin() const {
  static std::string blank;
  if (!bookMetadataCache || !bookMetadataCache->isLoaded()) {
    return blank;
  }
  return bookMetadataCache->coreMetadata.asin;
}

const std::string& Epub::getAuthorSort() const {
  static std::string blank;
  if (!bookMetadataCache || !bookMetadataCache->isLoaded()) {
    return blank;
  }
  return bookMetadataCache->coreMetadata.authorSort;
}

bool Epub::readCachedLanguage(std::string& language, bool& rightToLeft) const {
  return BookMetadataCache::readLanguage(cachePath, language, rightToLeft);
}

const std::string& Epub::getLanguage() const {
  static std::string blank;
  if (!bookMetadataCache || !bookMetadataCache->isLoaded()) {
    return blank;
  }

  return bookMetadataCache->coreMetadata.language;
}

PageProgression Epub::pageProgression() const {
  if (!bookMetadataCache || !bookMetadataCache->isLoaded()) return PageProgression::Default;
  return bookMetadataCache->coreMetadata.pageProgression;
}

const std::string& Epub::getSeries() const {
  static std::string blank;
  if (!bookMetadataCache || !bookMetadataCache->isLoaded()) {
    return blank;
  }
  return bookMetadataCache->coreMetadata.series;
}

const std::string& Epub::getSeriesIndex() const {
  static std::string blank;
  if (!bookMetadataCache || !bookMetadataCache->isLoaded()) {
    return blank;
  }
  return bookMetadataCache->coreMetadata.seriesIndex;
}

std::string Epub::getDescription() const {
  if (!bookMetadataCache || !bookMetadataCache->isLoaded()) return {};
  MetadataSidecarFields sidecar;
  if (MetadataSidecar::read(filepath, sidecar) == MetadataSidecar::Result::Read && !sidecar.description.empty()) {
    return std::move(sidecar.description);
  }
  if (!bookMetadataCache->coreMetadata.description.empty()) return bookMetadataCache->coreMetadata.description;
  return bookMetadataCache->readDescription();
}

std::string Epub::getCoverBmpPath(bool cropped) const {
  const auto coverFileName = std::string("cover") + (cropped ? "_crop" : "");
  return cachePath + "/" + coverFileName + ".bmp";
}

std::string Epub::getCoverImageCachePath() const { return cachePath + "/cover.img"; }

std::string Epub::getCoverItemHref() const {
  if (!bookMetadataCache || !bookMetadataCache->isLoaded()) return "";
  return bookMetadataCache->coreMetadata.coverItemHref;
}

bool Epub::coverImageWhole(FsFile& image) const {
  const auto format = ImageFormatDetector::detect(image);
  if (format == ImageFormatDetector::Format::Unknown) return false;
  if (endsWithItsEndMark(image, format)) return true;
  // Bytes behind the end mark, or no mark in the book's own file. One the archive holds plain is decoded from there
  // (openStoredCoverInPlace()), where even a JPEG without its mark decodes; from cover.img it does not.
  const std::string href = getCoverItemHref();
  uint32_t entryOffset = 0;
  uint32_t plainSize = 0;
  if (getStoredItemRange(href, &entryOffset, &plainSize)) return false;
  // Another extraction of a compressed one gives the same bytes. cover.img gets its name when it is whole; before 2.60
  // it was written in place, and what a power cut left of one is shorter than the archive's entry.
  size_t entrySize = 0;
  bool sizeExact = true;
  return getItemSize(href, &entrySize, &sizeExact) && (!sizeExact || image.size() == entrySize);
}

bool Epub::coverImageCachedValidOnly() const {
  const auto coverCachePath = getCoverImageCachePath();
  if (!Storage.exists(coverCachePath.c_str())) return false;
  FsFile existing;
  if (!Storage.openFileForRead("EBP", coverCachePath, existing)) {
    existing.close();
    return true;  // can't open to validate — assume valid, let the decode fail if needed
  }
  const bool whole = coverImageWhole(existing);
  existing.close();
  return whole;
}

bool Epub::coverImageCachedButUnsupported() const {
  const auto coverCachePath = getCoverImageCachePath();
  if (!Storage.exists(coverCachePath.c_str())) return false;
  FsFile existing;
  if (!Storage.openFileForRead("EBP", coverCachePath, existing)) {
    existing.close();
    return false;  // can't open to validate — treat as transient, not as a permanent verdict
  }
  const uint32_t size = existing.size();
  const auto fmt = ImageFormatDetector::detect(existing);
  existing.close();
  // ImageFormatDetector::detect sniffs the first 8 bytes only, and those are the first bytes the
  // sliced extractor writes — so a PARTIALLY extracted PNG/JPEG/GIF already sniffs correctly
  // and never reaches this verdict. Requiring the full 8 bytes is what keeps a mid-extraction
  // file (0..7 bytes on disk) from being condemned as undecodable.
  return size >= COVER_FORMAT_SNIFF_BYTES && fmt == ImageFormatDetector::Format::Unknown;
}

bool Epub::coverImageCachedAndValid(bool allowExtract) const {
  // Fast path: already-extracted and valid — no inflate needed in either mode.
  if (coverImageCachedValidOnly()) return true;
  // Not cached. Only the extracting mode may inflate it now; the non-extracting mode
  // defers to a sliced extractor so a multi-MB inflate never runs in one loop() tick.
  return allowExtract && ensureCoverImageCached();
}

bool Epub::ensureCoverImageCached() const {
  const auto coverCachePath = getCoverImageCachePath();
  if (Storage.exists(coverCachePath.c_str())) {
    FsFile existing;
    if (Storage.openFileForRead("EBP", coverCachePath, existing)) {
      const bool whole = coverImageWhole(existing);
      existing.close();
      if (whole) return true;
    } else {
      existing.close();
      return true;  // can't open to validate — assume valid, let generateThumbBmp fail if needed
    }
    LOG_ERR("EBP", "Cached cover.img is incomplete or unsupported, deleting: %s", coverCachePath.c_str());
    Storage.remove(coverCachePath.c_str());
  }

  // Sidecar cover: a .jpg/.jpeg/.png/.bmp file alongside the EPUB takes priority
  // over the embedded cover image (same resolution, no ZIP decompression needed).
  const auto sep = filepath.find_last_of("/\\");
  const auto dot = filepath.rfind('.');
  if (dot != std::string::npos && (sep == std::string::npos || dot > sep)) {
    const std::string base = filepath.substr(0, dot);
    for (const char* ext : {".jpg", ".jpeg", ".png", ".bmp", ".JPG", ".JPEG", ".PNG", ".BMP"}) {
      const std::string candidate = base + ext;
      if (Storage.exists(candidate.c_str())) {
        // Whole or not at all. After a card error the next call tries again: the embedded cover, cached here instead,
        // would stand for the sidecar from then on.
        const std::string part = coverCachePath + ".part";
        const bool copied =
            Storage.copyFile("EBP", candidate, part.c_str()) && Storage.rename(part.c_str(), coverCachePath.c_str());
        if (!copied) Storage.remove(part.c_str());
        LOG_DBG("EBP", "Sidecar cover %s: %s", copied ? "cached" : "could not be copied", candidate.c_str());
        return copied;
      }
    }
  }

  if (!bookMetadataCache || !bookMetadataCache->isLoaded()) {
    LOG_ERR("EBP", "Cannot extract cover image, cache not loaded");
    return false;
  }

  const auto coverImageHref = bookMetadataCache->coreMetadata.coverItemHref;
  if (coverImageHref.empty()) {
    LOG_ERR("EBP", "No known cover image");
    return false;
  }

  if (!extractItemToFile(coverImageHref, coverCachePath)) {
    LOG_ERR("EBP", "Failed to read cover image from EPUB: %s", coverImageHref.c_str());
    return false;
  }

  FsFile coverFile;
  if (!Storage.openFileForRead("EBP", coverCachePath, coverFile)) return false;
  const bool empty = coverFile.size() == 0;
  const auto fmt = empty ? ImageFormatDetector::Format::Unknown : ImageFormatDetector::detect(coverFile);
  coverFile.close();
  if (empty || fmt == ImageFormatDetector::Format::Unknown) {
    LOG_ERR("EBP", "Cover image %s: %s", empty ? "extracted as empty file" : "has unsupported format",
            coverImageHref.c_str());
    Storage.remove(coverCachePath.c_str());
    return false;
  }

  LOG_DBG("EBP", "Cover image cached: %s", coverCachePath.c_str());
  return true;
}

namespace {
// A cover/thumbnail BMP whose write was interrupted (reboot/abort mid-decode) is left truncated:
// the header is intact but the pixel rows are short, so it passes a size>0 / exists check yet
// cannot be drawn (GFX "Failed to read row N"). Reuse a cached BMP only if it actually holds all
// its declared rows; otherwise the caller must regenerate it. Returns false for a 0-byte sentinel
// too (callers handle that separately as a permanent-failure marker).
bool coverBmpComplete(const std::string& path) {
  FsFile f;
  if (!Storage.openFileForRead("EBP", path, f)) return false;
  if (f.size() == 0) {
    f.close();
    return false;
  }
  Bitmap bmp(f);
  // Also require 8 bpp: covers cached by an earlier firmware are 2-bit, which still
  // parses fine but has already been quantized to four levels. Treating those as
  // valid would pin every existing book to the old format forever, so reject them
  // here and let the caller regenerate once.
  const bool ok = bmp.parseHeaders() == BmpReaderError::Ok && bmp.isComplete() && bmp.getBpp() == 8;
  f.close();
  return ok;
}

// A thumbnail worth keeping: every pixel row present, and no larger than its slot (the themes draw
// thumbs 1:1; an oversized one from an older crop mode would be rescaled, aliasing its dither).
// The generators' own "already done" short-circuit. It used coverBmpComplete() until that learned
// to demand 8 bpp for the sleep-screen cover (ee71b96c8, 2026-08-05), which no 1-bit thumbnail
// passes: every generator call re-decoded a thumbnail that was already there. Mirrors
// ReaderActivity::isCoverThumbComplete, which the callers check first.
bool thumbBmpComplete(const std::string& path, const int slotWidth, const int slotHeight) {
  FsFile f;
  if (!Storage.openFileForRead("EBP", path, f)) return false;
  if (f.size() == 0) {
    f.close();
    return false;
  }
  Bitmap bmp(f);
  bool ok = bmp.parseHeaders() == BmpReaderError::Ok && bmp.isComplete();
  if (ok && slotWidth > 0 && slotHeight > 0 && (bmp.getWidth() > slotWidth || bmp.getHeight() > slotHeight)) {
    ok = false;
  }
  f.close();
  return ok;
}
}  // namespace

bool Epub::coverBmpReady(bool cropped) const { return coverBmpComplete(getCoverBmpPath(cropped)); }

bool Epub::generateCoverBmp(bool cropped) const {
  // Reuse only a COMPLETE cached BMP; a truncated one (interrupted write) must be regenerated.
  if (coverBmpReady(cropped)) return true;
  Storage.remove(getCoverBmpPath(cropped).c_str());  // drop any partial before regenerating

  if (!ensureCoverImageCached()) return false;

  const auto coverCachePath = getCoverImageCachePath();
  FsFile coverImage;
  if (!Storage.openFileForRead("EBP", coverCachePath, coverImage)) return false;

  const auto detectedFormat = ImageFormatDetector::detect(coverImage);
  if (detectedFormat == ImageFormatDetector::Format::Jpeg) {
    LOG_DBG("EBP", "Generating BMP from JPEG cover image (%s mode)", cropped ? "cropped" : "fit");
  } else if (detectedFormat == ImageFormatDetector::Format::Png) {
    LOG_DBG("EBP", "Generating BMP from PNG cover image (%s mode)", cropped ? "cropped" : "fit");
  } else {
    LOG_ERR("EBP", "Cover image has unsupported format");
    coverImage.close();
    return false;
  }

  // 8-bit: this cover is drawn only by the sleep screen, which dithers at draw time
  // and can apply the adaptive tone filter. Quantizing to 4 levels here would throw
  // away the tonal range that filter needs. Thumbnails stay 1-bit -- they are drawn
  // on the home screen's BW-plane path and are a different artifact entirely.
  const bool success = ImageToBmp::convert(
      "EBP", coverImage,
      detectedFormat == ImageFormatDetector::Format::Jpeg ? ImageToBmp::Format::Jpeg : ImageToBmp::Format::Png,
      getCoverBmpPath(cropped), ImageToBmp::Target{.crop = cropped});
  if (!success) LOG_ERR("EBP", "Failed to generate BMP from cover image");

  LOG_DBG("EBP", "Generated BMP from cover image, success: %s", success ? "yes" : "no");
  return success;
}

std::string Epub::getThumbBmpPath() const { return cachePath + "/thumb_[HEIGHT].bmp"; }
std::string Epub::getThumbBmpPath(int height) const { return cachePath + "/thumb_" + std::to_string(height) + ".bmp"; }
std::string Epub::getThumbBmpPath(int width, int height) const {
  return cachePath + "/thumb_" + std::to_string(width) + "x" + std::to_string(height) + ".bmp";
}

void Epub::writeThumbSentinel(const std::string& thumbPath) {
  FsFile thumbBmp;
  Storage.openFileForWrite("EBP", thumbPath, thumbBmp);
  thumbBmp.close();
}

bool Epub::openStoredCoverInPlace(FsFile& out, uint32_t* offset) const {
  const std::string href = getCoverItemHref();
  if (href.empty() || !offset) return false;

  // Ask the archive at most once per book (see CoverMetadataMemo::stored).
  const bool memoUsable = g_coverMemo.valid && g_coverMemo.path == filepath;
  uint32_t size = 0;
  if (memoUsable && g_coverMemo.stored >= 0) {
    if (g_coverMemo.stored == 0) return false;
    *offset = g_coverMemo.storedOffset;
    size = g_coverMemo.storedSize;
  } else {
    const bool stored = getStoredItemRange(href, offset, &size) && size != 0;
    if (memoUsable) {
      g_coverMemo.stored = stored ? 1 : 0;
      g_coverMemo.storedOffset = *offset;
      g_coverMemo.storedSize = size;
    }
    if (!stored) return false;
  }
  if (!Storage.openFileForRead("EBP", filepath, out)) return false;
  if (!out.seek(*offset)) {
    out.close();
    return false;
  }
  LOG_DBG("EBP", "Cover is stored: decoding in place, no extraction (%u bytes at %u)", static_cast<unsigned>(size),
          static_cast<unsigned>(*offset));
  return true;
}

ThumbResult Epub::generateThumbBmp(int height, bool allowExtract, BuildArena* scratch) const {
  // By height alone: 6:10, filled and cut.
  return generateThumbAt(getThumbBmpPath(height), height * 3 / 5, height, allowExtract, scratch, /*crop=*/true);
}

ThumbResult Epub::generateThumbBmp(int width, int height, bool allowExtract, BuildArena* scratch,
                                   const bool crop) const {
  return generateThumbAt(getThumbBmpPath(width, height), width, height, allowExtract, scratch, crop);
}

ThumbResult Epub::generateThumbAt(const std::string& thumbPath, const int width, const int height,
                                  const bool allowExtract, BuildArena* scratch, const bool crop) const {
  {
    FsFile existing;
    if (Storage.openFileForRead("EBP", thumbPath, existing)) {
      const uint32_t sz = existing.size();
      existing.close();
      if (sz == 0) {  // 0-byte sentinel — a prior pass proved this cover structurally absent.
        LOG_DBG("EBP", "Sentinel found for %dx%d thumb, skipping retry", width, height);
        return ThumbResult::StructurallyAbsent;
      }
      // size>0 is not "done": a thumb truncated by an interrupted write must be regenerated, not
      // returned as valid (the caller's completeness check would otherwise reject it forever and
      // loop). Reuse only a complete BMP; else fall through (openFileForWrite below truncates it).
      if (thumbBmpComplete(thumbPath, width, height)) return ThumbResult::Ok;
      LOG_DBG("EBP", "Existing %dx%d thumb is truncated — regenerating", width, height);
    }
  }

  // No cover item at all is structural — record a sentinel now regardless of allowExtract,
  // since no amount of extraction or retry can conjure a cover that the OPF doesn't declare.
  if (getCoverItemHref().empty()) {
    LOG_DBG("EBP", "No cover item for %dx%d — writing structural sentinel", width, height);
    writeThumbSentinel(thumbPath);
    return ThumbResult::StructurallyAbsent;
  }

  // An extracted-but-undecodable cover is structural, and must be answered BEFORE the
  // transient bail below: coverImageCachedAndValid() reports false for it exactly as it does
  // for a not-yet-extracted cover, so without this the caller re-runs the extractor, gets the
  // same bytes, and defers again — forever (observed: a .png that is really an AVIF, re-inflated
  // from the ZIP every ~1.3 s). The unsupported-format branch further down never sees it.
  if (coverImageCachedButUnsupported()) {
    LOG_ERR("EBP", "Cached cover.img is not a supported format for %dx%d — writing structural sentinel", width, height);
    writeThumbSentinel(thumbPath);
    return ThumbResult::StructurallyAbsent;
  }

  // Prefer the extracted cover.img when we have it; otherwise the cover can still be decoded
  // straight out of the archive if the ZIP stores it uncompressed, which skips the extraction
  // entirely. Measured on X4: four carousel covers spent ~6.0 s being copied to cover.img before
  // any of them could be decoded.
  FsFile coverImage;
  uint32_t coverBase = 0;
  if (coverImageCachedAndValid(allowExtract)) {
    if (!Storage.openFileForRead("EBP", getCoverImageCachePath(), coverImage)) return ThumbResult::TransientFail;
  } else if (!openStoredCoverInPlace(coverImage, &coverBase)) {
    // Neither cached nor stored (a deflated entry has to be inflated first). No sentinel — let
    // the sliced extractor produce it, or retry next pass/boot. The caller counts these.
    LOG_DBG("EBP", "cover.img not cached/valid for %dx%d — transient, deferring", width, height);
    return ThumbResult::TransientFail;
  }

  const auto detectedFormat = ImageFormatDetector::detect(coverImage, coverBase);
  if (detectedFormat == ImageFormatDetector::Format::Unknown) {
    // Cover extracted but its format is unsupported — structural, re-extraction yields the same
    // bytes. Sentinel so we stop trying.
    LOG_ERR("EBP", "Cached cover image is not a supported format — writing structural sentinel");
    coverImage.close();
    writeThumbSentinel(thumbPath);
    return ThumbResult::StructurallyAbsent;
  }

  const bool jpeg = detectedFormat == ImageFormatDetector::Format::Jpeg;
  LOG_DBG("EBP", "Generating %dx%d thumb BMP from %s cover image", width, height, jpeg ? "JPEG" : "PNG");
  if (!ImageToBmp::convert("EBP", coverImage, jpeg ? ImageToBmp::Format::Jpeg : ImageToBmp::Format::Png, thumbPath,
                           ImageToBmp::Target{.width = width, .height = height, .crop = crop, .scratch = scratch})) {
    // Aborted for input, a plain decode failure or a thumb that would not open: transient. The partial
    // thumb is gone (never left as a false sentinel); the caller retries / counts it.
    LOG_DBG("EBP", "Thumb decode for %dx%d did not complete — removed, transient", width, height);
    return ThumbResult::TransientFail;
  }
  LOG_DBG("EBP", "Generated %dx%d thumb BMP from cover image", width, height);
  return ThumbResult::Ok;
}

ThumbResult Epub::generateThumbBmps(const std::pair<int, int>* sizes, const int count, const bool allowExtract,
                                    BuildArena* scratch) const {
  constexpr int kMax = JpegToBmpConverter::kMaxTargets;
  if (sizes == nullptr || count < 1 || count > kMax) return ThumbResult::TransientFail;

  // Which sizes still need a BMP. A sentinel on any of them answers for the cover as a whole: it is
  // written only when the cover itself is absent or undecodable, which no size can change.
  bool needed[kMax] = {};
  int neededCount = 0;
  for (int i = 0; i < count; ++i) {
    const std::string path = getThumbBmpPath(sizes[i].first, sizes[i].second);
    FsFile existing;
    if (Storage.openFileForRead("EBP", path, existing)) {
      const uint32_t sz = existing.size();
      existing.close();
      if (sz == 0) {
        LOG_DBG("EBP", "Sentinel found for %dx%d thumb, skipping retry", sizes[i].first, sizes[i].second);
        return ThumbResult::StructurallyAbsent;
      }
      if (thumbBmpComplete(path, sizes[i].first, sizes[i].second)) continue;
      LOG_DBG("EBP", "Existing %dx%d thumb is truncated — regenerating", sizes[i].first, sizes[i].second);
    }
    needed[i] = true;
    ++neededCount;
  }
  if (neededCount == 0) return ThumbResult::Ok;
  const auto sentinelAll = [&] {
    for (int i = 0; i < count; ++i) {
      if (needed[i]) writeThumbSentinel(getThumbBmpPath(sizes[i].first, sizes[i].second));
    }
  };

  // The same structural answers as the single-size overload, before the transient bail.
  if (getCoverItemHref().empty()) {
    LOG_DBG("EBP", "No cover item — writing structural sentinels for %d thumb size(s)", neededCount);
    sentinelAll();
    return ThumbResult::StructurallyAbsent;
  }
  if (coverImageCachedButUnsupported()) {
    LOG_ERR("EBP", "Cached cover.img is not a supported format — writing structural sentinels");
    sentinelAll();
    return ThumbResult::StructurallyAbsent;
  }

  FsFile coverImage;
  uint32_t coverBase = 0;
  if (coverImageCachedAndValid(allowExtract)) {
    if (!Storage.openFileForRead("EBP", getCoverImageCachePath(), coverImage)) return ThumbResult::TransientFail;
  } else if (!openStoredCoverInPlace(coverImage, &coverBase)) {
    LOG_DBG("EBP", "cover.img not cached/valid for %d thumb size(s) — transient, deferring", neededCount);
    return ThumbResult::TransientFail;
  }

  const auto detectedFormat = ImageFormatDetector::detect(coverImage, coverBase);
  if (detectedFormat == ImageFormatDetector::Format::Unknown) {
    LOG_ERR("EBP", "Cached cover image is not a supported format — writing structural sentinels");
    coverImage.close();
    sentinelAll();
    return ThumbResult::StructurallyAbsent;
  }

  // Open every output before decoding. Opening for write truncates, and a 0-byte thumb reads as a
  // "no cover" sentinel, so whatever was opened is removed again on any way out that fails.
  FsFile thumbs[kMax];
  const auto removeOutputs = [&] {
    for (int i = 0; i < count; ++i) {
      if (!needed[i]) continue;
      if (thumbs[i]) thumbs[i].close();
      Storage.remove(getThumbBmpPath(sizes[i].first, sizes[i].second).c_str());
    }
  };
  for (int i = 0; i < count; ++i) {
    if (needed[i] && !Storage.openFileForWrite("EBP", getThumbBmpPath(sizes[i].first, sizes[i].second), thumbs[i])) {
      coverImage.close();
      removeOutputs();
      return ThumbResult::TransientFail;
    }
  }

  bool success = false;
  if (detectedFormat == ImageFormatDetector::Format::Jpeg) {
    JpegToBmpConverter::BmpTarget targets[kMax];
    int n = 0;
    for (int i = 0; i < count; ++i) {
      if (needed[i]) targets[n++] = JpegToBmpConverter::BmpTarget{&thumbs[i], sizes[i].first, sizes[i].second};
    }
    LOG_DBG("EBP", "Generating %d thumb BMP(s) from one JPEG cover decode", n);
    success = JpegToBmpConverter::jpegFileTo1BitBmpStreamsWithSizes(coverImage, targets, n, scratch);
  } else {
    // PNG: one conversion per size, each from the start of the image.
    success = true;
    for (int i = 0; i < count && success; ++i) {
      if (!needed[i]) continue;
      LOG_DBG("EBP", "Generating %dx%d thumb BMP from PNG cover image", sizes[i].first, sizes[i].second);
      success = coverImage.seek(coverBase) && PngToBmpConverter::pngFileTo1BitBmpStreamWithSize(
                                                  coverImage, thumbs[i], sizes[i].first, sizes[i].second);
    }
  }
  coverImage.close();

  if (!success) {
    // Whether aborted for input or a plain decode failure, this is transient: drop every partial
    // thumb (never leave one as a false sentinel) and let the caller retry / count it.
    LOG_DBG("EBP", "Thumb decode for %d size(s) did not complete — removing partials, transient", neededCount);
    removeOutputs();
    return ThumbResult::TransientFail;
  }
  for (int i = 0; i < count; ++i) {
    if (needed[i]) thumbs[i].close();
  }
  LOG_DBG("EBP", "Generated %d thumb BMP(s) from one cover decode", neededCount);
  return ThumbResult::Ok;
}

std::unique_ptr<CoverThumbSession> Epub::beginThumbSession(const std::pair<int, int>* sizes, const int count,
                                                           BuildArena* scratch) const {
  constexpr int kMax = JpegToBmpConverter::kMaxTargets;
  if (sizes == nullptr || count < 1 || count > kMax) return nullptr;

  // The same checks generateThumbBmps makes first, minus the answers it writes: any sentinel, or
  // every size already complete, is left to it.
  bool needed[kMax] = {};
  int neededCount = 0;
  for (int i = 0; i < count; ++i) {
    const std::string path = getThumbBmpPath(sizes[i].first, sizes[i].second);
    FsFile existing;
    if (Storage.openFileForRead("EBP", path, existing)) {
      const uint32_t sz = existing.size();
      existing.close();
      if (sz == 0) return nullptr;
      if (thumbBmpComplete(path, sizes[i].first, sizes[i].second)) continue;
    }
    needed[i] = true;
    ++neededCount;
  }
  if (neededCount == 0 || getCoverItemHref().empty() || coverImageCachedButUnsupported()) return nullptr;

  std::unique_ptr<CoverThumbSession> session(new (std::nothrow) CoverThumbSession());
  if (!session) return nullptr;
  uint32_t coverBase = 0;
  if (coverImageCachedAndValid(/*allowExtract=*/false)) {
    if (!Storage.openFileForRead("EBP", getCoverImageCachePath(), session->cover_)) return nullptr;
  } else if (!openStoredCoverInPlace(session->cover_, &coverBase)) {
    return nullptr;
  }
  if (ImageFormatDetector::detect(session->cover_, coverBase) != ImageFormatDetector::Format::Jpeg) return nullptr;

  JpegToBmpConverter::BmpTarget targets[kMax];
  for (int i = 0; i < count; ++i) {
    if (!needed[i]) continue;
    const int n = session->count_;
    session->paths_[n] = getThumbBmpPath(sizes[i].first, sizes[i].second);
    // Opening for write truncates; from here on the session removes this path unless it finishes.
    session->count_ = n + 1;
    if (!Storage.openFileForWrite("EBP", session->paths_[n], session->thumbs_[n])) return nullptr;
    targets[n] = JpegToBmpConverter::BmpTarget{&session->thumbs_[n], sizes[i].first, sizes[i].second};
  }
  session->jpeg_ = JpegThumbSession::begin(session->cover_, targets, session->count_, scratch);
  if (!session->jpeg_) return nullptr;
  LOG_DBG("EBP", "Sliced %s cover conversion for %d thumb size(s)",
          session->jpeg_->progressive() ? "progressive" : "baseline", session->count_);
  return session;
}

bool CoverThumbSession::progressive() const { return jpeg_ != nullptr && jpeg_->progressive(); }

CoverThumbSession::Status CoverThumbSession::continueSteps(const uint16_t units) {
  if (status_ != Status::Running) return status_;
  if (!jpeg_) {
    status_ = Status::Error;
    removeOutputs();
    return status_;
  }
  const auto st = jpeg_->continueSteps(units);
  if (st == JpegThumbSession::Status::Running) return Status::Running;
  jpeg_.reset();  // flushes (a no-op once Done) before the files close
  if (st == JpegThumbSession::Status::Done) {
    for (int i = 0; i < count_; ++i) thumbs_[i].close();
    cover_.close();
    status_ = Status::Done;
    LOG_DBG("EBP", "Generated %d thumb BMP(s) from one sliced cover decode", count_);
  } else {
    status_ = Status::Error;
    removeOutputs();
    LOG_DBG("EBP", "Sliced thumb decode for %d size(s) failed — removed partials, transient", count_);
  }
  return status_;
}

void CoverThumbSession::removeOutputs() {
  jpeg_.reset();
  for (int i = 0; i < count_; ++i) {
    if (thumbs_[i]) thumbs_[i].close();
    Storage.remove(paths_[i].c_str());
  }
  if (cover_) cover_.close();
}

CoverThumbSession::~CoverThumbSession() {
  if (status_ != Status::Done) {
    removeOutputs();
  } else if (cover_) {
    cover_.close();
  }
}

uint8_t* Epub::readItemContentsToBytes(const std::string& itemHref, size_t* size, const bool trailingNullByte) const {
  if (itemHref.empty() || txt_) {
    LOG_DBG("EBP", "Failed to read item, empty href");
    return nullptr;
  }

  const std::string path = FsHelpers::normalisePath(itemHref);

  ZipFile zip(filepath);
  primeZip(zip);
  const auto content = zip.readFileToMemory(path.c_str(), size, trailingNullByte);
  adoptZipDetails(zip);
  if (!content) {
    LOG_DBG("EBP", "Failed to read item %s", path.c_str());
    return nullptr;
  }

  return content;
}

bool Epub::readItemContentsToStream(const std::string& itemHref, Print& out, const size_t chunkSize, const bool* stop,
                                    BuildArena* scratch) const {
  if (itemHref.empty()) {
    LOG_DBG("EBP", "Failed to read item, empty href");
    return false;
  }

  if (txt_) return txt_->writeItem(itemHref, out, stop);

  // A lent region (the caller's, or the one lent to load()) hosts the read buffer and the inflate
  // ring when it has room for the largest ring; the decision is made before any byte reaches
  // `out`, so a refusal falls through to the heap path cleanly. A missing entry fails there
  // again, at negligible cost.
  BuildArena* const arena = scratch != nullptr ? scratch : loadScratch_;
  if (hostsStreamRead(arena)) return readItemContentsToStreamWithArena(itemHref, out, arena, stop);

  const std::string path = FsHelpers::normalisePath(itemHref);
  ZipFile zip(filepath);
  primeZip(zip);
  const bool ok = zip.readFileToStream(path.c_str(), out, chunkSize, stop);
  adoptZipDetails(zip);
  return ok;
}

bool Epub::readPackageMetadata(PackageMetadata& out, BuildArena* scratch, void* parserState) const {
  if (formatOf(filepath) != BookFormat::Epub) return false;  // a text has none
  std::string opfPath;
  size_t opfSize = 0;
  if (!findContentOpfFile(&opfPath) || !getItemSize(opfPath, &opfSize)) return false;
  // The package parser with no cache, as for a metadata sidecar. About 1 KB, so on the heap rather than in the
  // caller's frame. It holds the paths by reference.
  const std::string none;
  auto opf = makeUniqueNoThrow<ContentOpfParser>(none, none, opfSize, nullptr);
  if (opf && parserState) opf->setParserState(parserState);
  if (!opf || !opf->setup() || !readItemContentsToStream(opfPath, *opf, 1024, opf->metadataRead(), scratch)) {
    LOG_ERR("EBP", "Cannot read %s", opfPath.c_str());  // or no heap for the parser
    return false;
  }
  out.title = std::move(opf->title);
  out.author = std::move(opf->author);
  out.uniqueIdentifier = std::move(opf->uniqueIdentifier);
  out.uuidIdentifier = std::move(opf->uuidIdentifier);
  return true;
}

size_t Epub::readItemHeaderBytes(const std::string& itemHref, uint8_t* outBuf, const size_t maxBytes) const {
  if (itemHref.empty() || !outBuf || maxBytes == 0 || txt_) return 0;
  const std::string path = FsHelpers::normalisePath(itemHref);
  ZipFile zip(filepath);
  primeZip(zip);
  const size_t got = zip.readBytesFromEntry(path.c_str(), outBuf, maxBytes);
  adoptZipDetails(zip);
  return got;
}

bool Epub::readItemContentsToStreamWithArena(const std::string& itemHref, Print& out, BuildArena* arena,
                                             const bool* stop) const {
  const std::string path = FsHelpers::normalisePath(itemHref);
  ZipFile zip(filepath);
  primeZip(zip);

  // EntryReader is the only deflate path in ZipFile that can take an arena; readFileToStream
  // always mallocs. Same 1 KB chunk size as that path, so the SD write pattern is unchanged.
  ZipFile::EntryReader reader(zip, 1024, arena);
  ZipFile::FileStatSlim stat = {};
  const bool found = lookupItemStat(zip, path, &stat) == ZipFile::Lookup::Found;
  if (!found) LOG_ERR("EBP", "Entry not found: %s", path.c_str());
  const bool opened = found && reader.open(stat);
  adoptZipDetails(zip);
  return opened && drainEntry(reader, out, stop, path.c_str());
}

bool Epub::readSpineItemToStream(const int spineIndex, Print& out, const bool* stop, BuildArena* scratch,
                                 const size_t outputCap) const {
  // The cap is on the HTML, which is no shorter than its text.
  if (txt_) return txt_->writeItem(getSpineItem(spineIndex).href, out, stop, outputCap);
  ZipFile::FileStatSlim stat = {};
  if (!getSpineItemStat(spineIndex, &stat)) {
    LOG_ERR("EBP", "Spine item %d not found", spineIndex);
    return false;
  }
  // The read buffer and the inflate ring in a lent region when it has room for this read, a capped one's ring sized to
  // the cap (EntryReader::open(stat, cap)); else the heap.
  BuildArena* const arena = scratch != nullptr ? scratch : loadScratch_;
  const size_t readBytes = outputCap != 0 && (stat.uncompressedSize == 0 || stat.uncompressedSize > outputCap)
                               ? outputCap
                               : stat.uncompressedSize;
  const bool lent =
      arena != nullptr && arena->valid() && arena->capacity() - arena->used() >= spineReadScratchBytes(readBytes);
  ZipFile zip(filepath);
  primeZip(zip);
  ZipFile::EntryReader reader(zip, 1024, lent ? arena : nullptr);
  const bool opened = reader.open(stat, outputCap);
  adoptZipDetails(zip);
  char what[24];
  snprintf(what, sizeof(what), "spine item %d", spineIndex);
  return opened && drainEntry(reader, out, stop, what);
}

size_t Epub::spineReadScratchBytes(const size_t readBytes) {
  return 1024 + InflateReader::ringSizeFor(readBytes) + 2 * alignof(std::max_align_t);
}

bool Epub::drainEntry(ZipFile::EntryReader& reader, Print& out, const bool* stop, const char* what) {
  // Staging buffer on the stack rather than from the arena: the reader holds an arena block
  // until close(), and a nested block would have to be released before it (BuildArena is LIFO).
  // 512 B is nothing against the ~8 KB task stack.
  uint8_t buffer[512];
  bool done = false;
  while (!done) {
    size_t produced = 0;
    if (!reader.step(buffer, sizeof(buffer), &produced, &done)) {
      LOG_ERR("EBP", "Extract failed mid-stream: %s", what);
      return false;
    }
    if (produced > 0 && out.write(buffer, produced) != produced) {
      LOG_ERR("EBP", "Failed to write all extracted bytes: %s", what);
      return false;
    }
    if (stop && *stop) return true;
  }
  return true;
}

namespace {

// Buffers the extract's writes on their way to SD.
//
// Both stream paths below hand the sink 512 B - 1 KB at a time, which is how they read; written
// straight through, a cover-sized entry becomes thousands of single-sector SD writes. Device-
// measured on X4: 857182 bytes took ~17 s that way, ~50 KB/s, while the SAME file read back by
// the PNG decoder through its 2 KB buffer managed ~215 KB/s. Batching into EXTRACT_WRITE_BUFFER_
// BYTES lets SdFat issue multi-sector transfers instead.
//
// A null/failed buffer degrades to pass-through rather than failing the extract — slow is a
// nuisance, no cover is a bug.
class BufferedExtractSink : public Print {
 public:
  BufferedExtractSink(FsFile& file, uint8_t* buffer, const size_t capacity)
      : writer_(file, buffer, buffer ? capacity : 0) {}

  size_t write(const uint8_t byte) override { return write(&byte, 1); }
  size_t write(const uint8_t* data, const size_t size) override {
    if (!writer_.write(data, size)) return 0;
    accepted_ += size;
    return size;
  }

  // Named drain() rather than flush(): Print::flush() is virtual with a void return, and this
  // one's result decides whether the extract succeeded.
  bool drain() { return writer_.flush(); }
  // Bytes taken for the file: the extract's size once drain() succeeded.
  size_t accepted() const { return accepted_; }

 private:
  serialization::BufferedFileWriter writer_;
  size_t accepted_ = 0;
};

}  // namespace

bool Epub::extractItemToFileOnce(const std::string& itemHref, const std::string& destPath, BuildArena* arena) const {
  // Written under a temporary name and renamed once complete, so a reset or power loss mid-way
  // never leaves a short file under the real name. Consumers trust an existing extract as-is
  // (ImageBlock::ensureExtracted), and a truncated JPEG read as "no SOF marker" on every visit
  // of its page -- an image lost until someone deleted the file by hand (X3 2026-09-25).
  const std::string partPath = destPath + ".part";
  // The size the extract must reach. The stream paths do not guarantee it: the arena path's
  // inflate stops where the DEFLATE stream ends, whatever the entry's size says. A short file
  // would be trusted as the entry on every later visit, like the truncated one above.
  size_t entrySize = 0;
  bool sizeExact = true;
  if (!getItemSize(itemHref, &entrySize, &sizeExact)) {
    LOG_ERR("EBP", "No entry to extract: %s", itemHref.c_str());
    return false;
  }
  FsFile destFile;
  if (!Storage.openFileForWrite("EBP", partPath, destFile)) {
    LOG_ERR("EBP", "Failed to open dest for extract: %s", partPath.c_str());
    return false;
  }
  // The write buffer is reserved BEFORE the reader takes its own block, because BuildArena is
  // LIFO: the reader is created and released inside the call below, so it must sit on top of
  // this one. So it takes the arena only where the reader's ring still fits above it: 4 KB on the heap costs less than
  // the 33 KB that would otherwise go there. Falls back to a heap buffer, and then to pass-through.
  BuildArena::Block writeBlock;
  uint8_t* writeBuf = nullptr;
  std::unique_ptr<uint8_t[]> heapWriteBuf;
  if (arena && arena->valid() && arena->capacity() - arena->used() >= EXTRACT_ARENA_BYTES) {
    writeBlock = arena->reserveBlock();
    writeBuf = static_cast<uint8_t*>(arena->alloc(EXTRACT_WRITE_BUFFER_BYTES));
  }
  if (!writeBuf) {
    heapWriteBuf = makeUniqueNoThrow<uint8_t[]>(EXTRACT_WRITE_BUFFER_BYTES);
    writeBuf = heapWriteBuf.get();
  }

  bool ok;
  {
    BufferedExtractSink sink(destFile, writeBuf, EXTRACT_WRITE_BUFFER_BYTES);
    ok = arena ? readItemContentsToStreamWithArena(itemHref, sink, arena, nullptr)
               : readItemContentsToStream(itemHref, sink, 1024);
    // Drain before the file is flushed/closed, and let a failed final write fail the extract:
    // a short file would otherwise pass as a complete one and be decoded as garbage.
    if (!sink.drain()) ok = false;
    // An encrypted entry whose size its manifest does not give has only an estimate: there the
    // stream's own end, which the reader checks, is the entry's.
    if (ok && sizeExact && sink.accepted() != entrySize) {
      LOG_ERR("EBP", "Extract is %u bytes, entry is %u: %s", static_cast<unsigned>(sink.accepted()),
              static_cast<unsigned>(entrySize), itemHref.c_str());
      ok = false;
    }
  }
  if (writeBlock.valid()) arena->release(writeBlock);

  destFile.flush();
  // A close that fails left the file's size on the card unwritten: as short as a failed write.
  if (!destFile.close()) ok = false;
  if (!ok) {
    Storage.remove(partPath.c_str());
    return false;
  }
  // FAT cannot rename onto an existing name; a stale extract gives way to the fresh one.
  if (Storage.exists(destPath.c_str())) Storage.remove(destPath.c_str());
  if (!Storage.rename(partPath.c_str(), destPath.c_str())) {
    LOG_ERR("EBP", "Failed to move extract into place: %s", destPath.c_str());
    Storage.remove(partPath.c_str());
    return false;
  }
  return true;
}

bool Epub::extractItemToFile(const std::string& itemHref, const std::string& destPath, BuildArena* arena,
                             const bool heapRetry) const {
  if (itemHref.empty() || destPath.empty()) return false;
  if (arena) {
    if (extractItemToFileOnce(itemHref, destPath, arena)) return true;
    if (!heapRetry) return false;
    // EntryReader does NOT fall back to the heap once it has been given an arena — a short
    // arena just makes open() fail. Retry on the heap so passing one can only ever add a way
    // to succeed. extractItemToFileOnce() removed the partial file, so this starts clean.
    LOG_DBG("EBP", "Arena extract failed for %s, retrying on the heap", itemHref.c_str());
  }
  return extractItemToFileOnce(itemHref, destPath, nullptr);
}

ZipFile::Lookup Epub::lookUpItem(const std::string& itemHref, size_t* size, bool* exact) const {
  using Lookup = ZipFile::Lookup;
  if (txt_) {
    if (exact != nullptr) *exact = false;
    return TextBook::itemSize(itemHref, size) ? Lookup::Found : Lookup::NotThere;
  }
  const std::string path = FsHelpers::normalisePath(itemHref);
  ZipFile zip(filepath);
  primeZip(zip);
  ZipFile::FileStatSlim stat = {};
  const Lookup found = lookupItemStat(zip, path, &stat);
  adoptZipDetails(zip);
  if (found == Lookup::Unreadable) archiveUnread_ = true;
  if (found != Lookup::Found) return found;
  *size = static_cast<size_t>(stat.uncompressedSize);
  if (exact != nullptr) *exact = ZipFile::hasExactSize(stat);
  return found;
}

bool Epub::getStoredItemRange(const std::string& itemHref, uint32_t* offset, uint32_t* size) const {
  if (!offset || !size || txt_) return false;
  const std::string path = FsHelpers::normalisePath(itemHref);
  ZipFile zip(filepath);
  primeZip(zip);
  const bool ok = zip.getStoredEntryRange(path.c_str(), offset, size);
  adoptZipDetails(zip);
  return ok;
}

bool Epub::getSpineItemStat(const int spineIndex, ZipFile::FileStatSlim* out) const {
  if (!out || spineIndex < 0 || txt_) return false;
  const BookMetadataCache::SpineEntry spine = getSpineItem(spineIndex);
  // A found entry has a non-zero local-header offset. Offset 0 is the archive's FIRST local
  // header — in an EPUB that is always the uncompressed `mimetype` entry (spec-mandated first,
  // STORED), never a spine XHTML, so 0 means "not found by buildBookBin's walk" here. A false 0
  // would only cost this one spine a lookup (still correct), not a wrong result.
  if (spine.zipLocalHeaderOffset != 0) {
    *out = {spine.zipMethod, spine.zipCompressedSize, spine.zipUncompressedSize, spine.zipLocalHeaderOffset};
    return true;
  }

  // Not found by the walk (an entry stored in another case, say): looked up by name.
  ZipFile zip(filepath);
  primeZip(zip);
  const std::string entryPath = FsHelpers::normalisePath(spine.href);
  const bool ok = zip.loadFileStatSlim(entryPath.c_str(), out);
  adoptZipDetails(zip);
  return ok;
}

bool Epub::getSpineItemInflatedSize(const int spineIndex, size_t* size) const {
  if (bookMetadataCache && bookMetadataCache->isLoaded() && spineIndex >= 0 &&
      spineIndex < bookMetadataCache->getSpineCount()) {
    const size_t cumSize = getSpineItem(spineIndex).cumulativeSize;
    if (cumSize > 0) {
      const size_t prevCumSize = (spineIndex > 0) ? getSpineItem(spineIndex - 1).cumulativeSize : 0;
      *size = cumSize - prevCumSize;
      return true;
    }
  }
  return getItemSize(getSpineItem(spineIndex).href, size);
}

size_t Epub::bytesToInflate(const int spineIndex) const {
  size_t size = 0;
  return !txt_ && getSpineItemInflatedSize(spineIndex, &size) ? size : 0;
}

int Epub::getSpineItemsCount() const {
  if (!bookMetadataCache || !bookMetadataCache->isLoaded()) {
    return 0;
  }
  return bookMetadataCache->getSpineCount();
}

size_t Epub::getCumulativeSpineItemSize(const int spineIndex) const {
  for (const CumulativeSizeMemo& memo : cumulativeSizeMemo_) {
    if (memo.spine == spineIndex && spineIndex >= 0) return memo.size;
  }
  const size_t size = getSpineItem(spineIndex).cumulativeSize;
  if (bookMetadataCache && bookMetadataCache->isLoaded() && spineIndex >= 0 &&
      spineIndex < bookMetadataCache->getSpineCount()) {
    cumulativeSizeMemo_[cumulativeSizeMemoNext_] = {spineIndex, size};
    cumulativeSizeMemoNext_ = static_cast<uint8_t>((cumulativeSizeMemoNext_ + 1) % std::size(cumulativeSizeMemo_));
  }
  return size;
}

void Epub::forgetMetadataMemos() const {
  bookSizeMemo_ = SIZE_MAX;
  for (CumulativeSizeMemo& memo : cumulativeSizeMemo_) memo = {};
  cumulativeSizeMemoNext_ = 0;
  tocForSpineMemoSpine_ = -1;
  tocForSpineMemoToc_ = -1;
  tocEntryMemoIndex_ = -1;
  tocEntryMemo_ = {};
  for (CarryMemo& memo : carryMemo_) memo = {};
  carryMemoNext_ = 0;
}

BookMetadataCache::SpineEntry Epub::getSpineItem(const int spineIndex) const {
  if (!bookMetadataCache || !bookMetadataCache->isLoaded()) {
    LOG_ERR("EBP", "getSpineItem called but cache not loaded");
    return {};
  }

  if (spineIndex < 0 || spineIndex >= bookMetadataCache->getSpineCount()) {
    LOG_ERR("EBP", "getSpineItem index:%d is out of range", spineIndex);
    return bookMetadataCache->getSpineEntry(0);
  }

  return bookMetadataCache->getSpineEntry(spineIndex);
}

BookMetadataCache::TocEntry Epub::getTocItem(const int tocIndex) const {
  if (!bookMetadataCache || !bookMetadataCache->isLoaded()) {
    LOG_DBG("EBP", "getTocItem called but cache not loaded");
    return {};
  }

  if (syntheticTocFallbackEnabled && !hasReliableToc()) {
    const int spineCount = bookMetadataCache->getSpineCount();
    if (tocIndex < 0 || tocIndex >= spineCount) {
      LOG_DBG("EBP", "getTocItem synthetic index:%d is out of range", tocIndex);
      return {};
    }

    const auto spine = bookMetadataCache->getSpineEntry(tocIndex);
    return BookMetadataCache::TocEntry(tr(STR_SECTION_PREFIX) + std::to_string(tocIndex + 1), spine.href, "", 1,
                                       static_cast<int16_t>(tocIndex));
  }

  if (tocIndex < 0 || tocIndex >= bookMetadataCache->getTocCount()) {
    LOG_DBG("EBP", "getTocItem index:%d is out of range", tocIndex);
    return {};
  }

  if (tocEntryMemoIndex_ != tocIndex) {
    tocEntryMemo_ = bookMetadataCache->getTocEntry(tocIndex);
    tocEntryMemo_.anchor = FsHelpers::placeName(std::move(tocEntryMemo_.anchor));  // as the chapter's ids are kept
    tocEntryMemoIndex_ = tocIndex;
  }
  return tocEntryMemo_;
}

bool Epub::readTocLevels(const int first, const int count, uint8_t* const levels) const {
  if (!bookMetadataCache || !bookMetadataCache->isLoaded()) return false;
  if (syntheticTocFallbackEnabled && !hasReliableToc()) {
    if (first < 0 || count < 0 || first + count > bookMetadataCache->getSpineCount()) return false;
    std::fill_n(levels, count, uint8_t{1});
    return true;
  }
  return bookMetadataCache->readTocLevels(first, count, levels);
}

int Epub::getTocItemsCount() const {
  if (!bookMetadataCache || !bookMetadataCache->isLoaded()) {
    return 0;
  }

  if (syntheticTocFallbackEnabled && !hasReliableToc()) {
    return bookMetadataCache->getSpineCount();
  }

  return bookMetadataCache->getTocCount();
}

// work out the section index for a toc index
int Epub::getSpineIndexForTocIndex(const int tocIndex) const {
  if (!bookMetadataCache || !bookMetadataCache->isLoaded()) {
    LOG_ERR("EBP", "getSpineIndexForTocIndex called but cache not loaded");
    return -1;
  }

  if (syntheticTocFallbackEnabled && !hasReliableToc()) {
    if (tocIndex < 0 || tocIndex >= bookMetadataCache->getSpineCount()) {
      LOG_ERR("EBP", "getSpineIndexForTocIndex synthetic tocIndex %d out of range", tocIndex);
      return -1;
    }
    return tocIndex;
  }

  if (tocIndex < 0 || tocIndex >= bookMetadataCache->getTocCount()) {
    LOG_ERR("EBP", "getSpineIndexForTocIndex: tocIndex %d out of range", tocIndex);
    return -1;
  }

  return bookMetadataCache->getTocEntry(tocIndex).spineIndex;
}

bool Epub::hasReliableToc() const {
  if (tocReliability != TocReliability::Unknown) {
    return tocReliability == TocReliability::Reliable;
  }

  if (!bookMetadataCache || !bookMetadataCache->isLoaded()) {
    tocReliability = TocReliability::Unreliable;
    return false;
  }

  // Reliability is computed once at indexing time and persisted in book.bin's header.
  // This avoids the O(tocCount) seek-heavy scan that previously fired on first page load
  // for every book — a large web-novel TOC (~3000 entries) added several seconds of latency.
  const bool reliable = bookMetadataCache->isTocReliable();
  tocReliability = reliable ? TocReliability::Reliable : TocReliability::Unreliable;
  return reliable;
}

bool Epub::isCarriedSpine(const int spine, BuildArena* scratch) const {
  return carryVerdict(spine, scratch, /*forLayout=*/false);
}

bool Epub::carriedSpineForLayout(const int spine, BuildArena* scratch) const {
  return carryVerdict(spine, scratch, /*forLayout=*/true);
}

bool Epub::carryVerdict(const int spine, BuildArena* scratch, const bool forLayout) const {
  // A volume's heading in a TXT keeps a page of its own: what decides here reads the archive.
  if (spine < 0 || txt_) return false;
  for (const CarryMemo& memo : carryMemo_) {
    if (memo.spine == spine) return memo.carried;
  }
  const HeadingCarry::Verdict verdict = HeadingCarry::decide(*this, spine, scratch);
  const bool unknown = verdict == HeadingCarry::Verdict::Unknown;
  if (unknown && !forLayout) return false;
  if (unknown) {
    LOG_ERR("EBP",
            "Spine %d: whether its heading is carried cannot be told (a file not read); laid out as not, "
            "for this session",
            spine);
  }
  const bool carried = verdict == HeadingCarry::Verdict::Yes;
  // The oldest slot no settled answer holds; every slot settled, the oldest.
  size_t slot = carryMemoNext_;
  for (size_t i = 0; i < std::size(carryMemo_); ++i) {
    const size_t at = (carryMemoNext_ + i) % std::size(carryMemo_);
    if (!carryMemo_[at].settled) {
      slot = at;
      break;
    }
  }
  carryMemo_[slot] = {spine, carried, unknown};
  carryMemoNext_ = static_cast<uint8_t>((slot + 1) % std::size(carryMemo_));
  return carried;
}

int Epub::getTocIndexForSpineIndex(const int spineIndex) const {
  if (!bookMetadataCache || !bookMetadataCache->isLoaded()) {
    LOG_ERR("EBP", "getTocIndexForSpineIndex called but cache not loaded");
    return -1;
  }

  if (spineIndex < 0 || spineIndex >= bookMetadataCache->getSpineCount()) {
    LOG_ERR("EBP", "getTocIndexForSpineIndex: spineIndex %d out of range", spineIndex);
    return -1;
  }

  if (syntheticTocFallbackEnabled && !hasReliableToc()) {
    return spineIndex;
  }

  if (tocForSpineMemoSpine_ != spineIndex) {
    tocForSpineMemoToc_ = bookMetadataCache->tocIndexForSpine(spineIndex);
    tocForSpineMemoSpine_ = spineIndex;
  }
  return tocForSpineMemoToc_;
}

size_t Epub::getBookSize() const {
  if (!bookMetadataCache || !bookMetadataCache->isLoaded() || bookMetadataCache->getSpineCount() == 0) {
    return 0;
  }
  if (bookSizeMemo_ == SIZE_MAX) bookSizeMemo_ = getSpineItem(getSpineItemsCount() - 1).cumulativeSize;
  return bookSizeMemo_;
}

int Epub::getLargestSpineIndex() const {
  if (!bookMetadataCache || !bookMetadataCache->isLoaded()) return -1;
  return bookMetadataCache->largestSpineIndex();
}

int Epub::getSpineIndexForTextReference() const {
  if (!bookMetadataCache || !bookMetadataCache->isLoaded()) {
    LOG_ERR("EBP", "getSpineIndexForTextReference called but cache not loaded");
    return 0;
  }
  LOG_DBG("EBP", "Core Metadata: cover(%d)=%s, textReference(%d)=%s",
          bookMetadataCache->coreMetadata.coverItemHref.size(), bookMetadataCache->coreMetadata.coverItemHref.c_str(),
          bookMetadataCache->coreMetadata.textReferenceHref.size(),
          bookMetadataCache->coreMetadata.textReferenceHref.c_str());

  if (bookMetadataCache->coreMetadata.textReferenceHref.empty()) {
    // there was no textReference in epub, so we return 0 (the first chapter)
    return 0;
  }

  // Asked for by the first open's font examination and again by the reader: looked up once.
  if (textReferenceSpine_ < 0) {
    const int found = bookMetadataCache->findSpineIndexByHref(bookMetadataCache->coreMetadata.textReferenceHref, false);
    if (found >= 0) {
      LOG_DBG("EBP", "Text reference %s found at index %d", bookMetadataCache->coreMetadata.textReferenceHref.c_str(),
              found);
    } else {
      LOG_DBG("EBP", "Section not found for text reference");
    }
    textReferenceSpine_ = found >= 0 ? found : 0;
  }
  return textReferenceSpine_;
}

ProgressPpb Epub::calculateProgress(const int currentSpineIndex, const ProgressPpb inSpine) const {
  const size_t bookSize = getBookSize();
  if (bookSize == 0) {
    return ProgressPpb();
  }
  const size_t prevChapterSize = (currentSpineIndex >= 1) ? getCumulativeSpineItemSize(currentSpineIndex - 1) : 0;
  const size_t curChapterSize = getCumulativeSpineItemSize(currentSpineIndex) - prevChapterSize;
  return ProgressPpb::across(static_cast<uint32_t>(prevChapterSize), static_cast<uint32_t>(curChapterSize),
                             static_cast<uint32_t>(bookSize), inSpine);
}

void Epub::streamPrintedPageEntries(
    const std::string& path,
    const std::function<bool(const std::string&, const std::string&, const std::string&)>& visit) {
  if (!Storage.exists(path.c_str())) {
    return;
  }
  FsFile f;
  if (!Storage.openFileForRead("EBP", path, f)) {
    return;
  }
  // Six reads an entry, through a window.
  uint8_t window[512];
  serialization::BufferedFileReader in(f, window, sizeof(window));
  uint16_t count = 0;
  in.readPod(count);
  // Reused across iterations — labels/hrefs are short, so this never grows into the ~200 KB block
  // the full list would reserve. count is never used to pre-size anything: a corrupt/oversized
  // count simply runs the loop until readString hits EOF or a malformed field and we stop.
  std::string href, anchor, label;
  for (uint16_t i = 0; i < count; i++) {
    if (!in.readString(href) || !in.readString(anchor) || !in.readString(label)) {
      break;  // malformed / oversized field: stop rather than risk desync
    }
    if (!visit(href, anchor, label)) {
      break;
    }
  }
  f.close();
}

// Mirror of parsePrintedPageLabel (EpubReaderActivity): non-empty, all digits, <= 999999.
static std::optional<int> parseNumericPageLabel(const std::string& label) {
  if (label.empty()) return std::nullopt;
  int value = 0;
  for (char c : label) {
    if (c < '0' || c > '9') return std::nullopt;
    value = value * 10 + (c - '0');
    if (value > 999999) return std::nullopt;
  }
  return value;
}

bool Epub::hasNumericPrintedPages() const {
  bool found = false;
  streamPrintedPageEntries(getCachePath() + "/pagelist.bin",
                           [&](const std::string&, const std::string&, const std::string& label) {
                             if (parseNumericPageLabel(label)) {
                               found = true;
                               return false;  // short-circuit
                             }
                             return true;
                           });
  return found;
}

bool Epub::getPrintedPageLabelRange(int& minLabel, int& maxLabel) const {
  int lo = std::numeric_limits<int>::max();
  int hi = std::numeric_limits<int>::min();
  streamPrintedPageEntries(getCachePath() + "/pagelist.bin",
                           [&](const std::string&, const std::string&, const std::string& label) {
                             if (const auto n = parseNumericPageLabel(label)) {
                               if (*n < lo) lo = *n;
                               if (*n > hi) hi = *n;
                             }
                             return true;
                           });
  if (hi < lo) return false;  // no numeric labels
  minLabel = lo;
  maxLabel = hi;
  return true;
}

std::optional<Epub::PrintedPageEntry> Epub::findPrintedPageByLabel(int target) const {
  std::optional<PrintedPageEntry> match;
  streamPrintedPageEntries(getCachePath() + "/pagelist.bin",
                           [&](const std::string& href, const std::string& anchor, const std::string& label) {
                             if (const auto n = parseNumericPageLabel(label); n && *n == target) {
                               match = PrintedPageEntry{href, FsHelpers::placeName(anchor), label};
                               return false;  // first match wins (file order)
                             }
                             return true;
                           });
  return match;
}

int Epub::resolveLinkToSpineIndex(const std::string& href, const int fromSpineIndex) const {
  if (!href.empty() && href[0] == '#') return fromSpineIndex;
  // The folder of the document holding the link, as the section build derives it for the image srcs (contentBase).
  std::string base;
  if (fromSpineIndex >= 0 && fromSpineIndex < getSpineItemsCount()) {
    base = getSpineItem(fromSpineIndex).href;
    const size_t slash = base.find_last_of('/');
    base.resize(slash != std::string::npos ? slash + 1 : 0);
  }
  return resolveHrefToSpineIndex(href, base);
}

int Epub::getSpineIndexForPath(const std::string& path) const {
  if (!bookMetadataCache || !bookMetadataCache->isLoaded()) return -1;
  return bookMetadataCache->findSpineIndexByHref(path, true);
}

int Epub::resolveHrefToSpineIndex(const std::string& href, const std::string_view linkBase) const {
  if (!bookMetadataCache || !bookMetadataCache->isLoaded()) return -1;

  // Split before decoding so escaped '#' characters in filenames stay part of the path.
  const size_t hashPos = href.find('#');
  const std::string rawTarget = hashPos != std::string::npos ? href.substr(0, hashPos) : href;
  const std::string asWritten = FsHelpers::bookPathOf({}, rawTarget);

  // Same-file reference (anchor-only)
  if (asWritten.empty()) return -1;
  if (linkBase.empty()) return bookMetadataCache->findSpineIndexByHref(asWritten, true);

  // The href within its document's folder, as the parser resolves an image's src. A spine href is a path from the
  // zip root, the OPF's folder included, as the folder is. "../b/ch.xhtml" in OEBPS/a/ch.xhtml once normalised to
  // "b/ch.xhtml", which names no spine item under OEBPS/, and the first ch.xhtml of the spine (OEBPS/a/'s) won.
  const std::string target = FsHelpers::bookPathOf(linkBase, rawTarget);
  return bookMetadataCache->findSpineIndexByHref(target, true, asWritten);
}
