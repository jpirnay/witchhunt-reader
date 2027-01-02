#pragma once

#include <BookCache.h>
#include <Print.h>

#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "Epub/BookFormat.h"
#include "Epub/BookMetadataCache.h"
#include "Epub/EpubImageManifest.h"
#include "Epub/PackageMetadata.h"
#include "Epub/ProgressPpb.h"
#include "Epub/ThumbResult.h"
#include "Epub/TocReliability.h"
#include "Epub/css/CssParser.h"

class ZipFile;
class BuildArena;         // lib/Memory — optional scratch for the extraction inflate ring
class CoverThumbSession;  // Epub/CoverThumbSession.h
class TextBook;           // Epub/TextBook.h
namespace book_protection {
enum class OpenResult : uint8_t;  // lib/BookProtection/BookSession.h
}

enum class OpfCacheMode { Disabled, Enabled };

class Epub {
  // the ncx file (EPUB 2)
  std::string tocNcxItem;
  // the nav file (EPUB 3)
  std::string tocNavItem;
  // the page-map.xml file (EPUB 2.01 printed page list, separate from NCX <pageList>)
  std::string pageMapItem;
  // where is the EPUBfile?
  std::string filepath;
  // Set for a plain text file, whose chapters are ranges of it: no archive is ever opened for it.
  std::unique_ptr<TextBook> txt_;
  // the base path for items in the EPUB file
  std::string contentBasePath;
  // Uniq cache key based on filepath
  std::string cachePath;
  // Spine and TOC cache
  std::unique_ptr<BookMetadataCache> bookMetadataCache;
  // CSS parser for styling
  std::unique_ptr<CssParser> cssParser;
  // Image manifest (dimensions + ZIP stat for every image in the epub)
  std::unique_ptr<EpubImageManifest> imageManifest;
  // CSS files
  std::vector<std::string> cssFiles;
  mutable TocReliability tocReliability = TocReliability::Unknown;
  // Library-level option: app code can override this per-book instance.
  bool syntheticTocFallbackEnabled = false;
  // See setLostTocRetryEnabled().
  bool lostTocRetryEnabled_ = false;
  // See setBuildProgress().
  void (*buildProgress_)(void* ctx, uint8_t percent) = nullptr;
  void* buildProgressCtx_ = nullptr;
  void reportBuildProgress(const uint8_t percent) const {
    if (buildProgress_ != nullptr) buildProgress_(buildProgressCtx_, percent);
  }

  bool findContentOpfFile(std::string* contentOpfFile) const;
  bool parseContentOpf(BookMetadataCache::BookMetadata& bookMetadata, OpfCacheMode cacheMode);
  // load()'s build for a TXT.
  bool buildFromTxt();
  // The JPEG/PNG a cover document (the guide's cover page, or an SVG wrapper named as the cover
  // image) shows, resolved against the document's folder; empty when it holds none. Of several of
  // the best kind (see CoverImageRefScanner), the largest file. Streams the document, never reads it
  // whole into RAM.
  std::string findCoverImageInDocument(const std::string& docHref) const;
  // The picture a cover reference leads to: the reference itself when it names a JPEG or PNG, else
  // the picture of the document it names (findCoverImageInDocument). A fragment is dropped.
  std::string coverPictureOf(const std::string& href) const;
  // The picture behind an EPUB 3 nav document's cover landmark (<a epub:type="cover">), or empty.
  // Streams the document through NavCoverScanner.
  std::string findCoverLandmark(const std::string& navHref) const;
  // Whether `href` may be the cover: it is in the archive and starts as a JPEG or a PNG does, whatever its name says.
  // True too while that cannot be told (a card that does not answer, a short heap).
  bool usableAsCover(const std::string& href) const;
  // writePageList=false leaves pagelist.bin alone: an NCX tried after a nav with a page list, a nav parsed again.
  bool parseTocNcxFile(bool writePageList = true) const;
  bool parseTocNavFile(bool writePageList = true) const;
  bool parsePageMapFile() const;
  void parseCssFiles(bool allNamed) const;  // allNamed: cssFiles holds every stylesheet the archive has
  // Compiles one stylesheet of `size` bytes for parseCssFiles, in `place` when one was kept for it. False when the
  // compile has failed, for this sheet and any after it. `lost` takes why a sheet the book has is not in the rules, or
  // not whole.
  bool compileStylesheet(const std::string& cssPath, std::optional<size_t> size, const CssParser::SheetPlace* place,
                         const char*& lost) const;
  bool discoverCssFilesFromZip();  // false when the card did not give every name

  // Session cache for the source ZIP's content fingerprint (one central-directory
  // walk per Epub instance; needsFirstOpenIndexing and load both consult it).
  mutable uint64_t zipFingerprint_ = 0;
  mutable bool zipFingerprintComputed_ = false;
  mutable bool zipFingerprintValid_ = false;
  // Session cache of the archive's EOCD details, harvested from the first successful ZipFile operation
  // and seeded into every later instance so the per-instance EOCD scan runs
  // once per book instead of once per item read.
  mutable ZipFile::ZipDetails zipDetails_ = {0, 0, false};
  // fingerprint.bin as this instance read it (readRecordedArchive()), read once: the cache checks before load() and
  // load() itself all ask. `hasArchiveFacts`: a record that also holds the EOCD facts and the encryption flag.
  struct RecordedArchive {
    uint64_t fingerprint = 0;
    uint32_t fileSize = 0;
    uint32_t centralDirOffset = 0;
    uint32_t centralDirSize = 0;
    uint32_t modified = 0;
    uint16_t totalEntries = 0;
    bool hasEncryptionXml = false;
    bool hasArchiveFacts = false;
  };
  mutable RecordedArchive recorded_;
  mutable int8_t recordedState_ = -1;  // -1 not read yet, 0 none (or unreadable), 1 read
  // A lookup since load() began building found the card not answering (lookUpItem()).
  mutable bool archiveUnread_ = false;
  // toc.retry's count as read once (readTocLossCount()); -1 not read yet.
  mutable int16_t tocLossCount_ = -1;
  // The lookup cursor of the last ZipFile, handed to the next (ZipFile::seedLookupCursor): the
  // package documents sit together, often behind every chapter and image, and a lookup that
  // started at the first entry each time read the whole directory for every one of them.
  mutable uint32_t zipLookupCursor_ = 0;
  // The last entry looked up by name and its stat. A document is sized and then read
  // (container.xml, the OPF, the NCX, each stylesheet), and the read's lookup was a second walk of
  // the directory for the same name. One entry: the reads that repeat follow straight on.
  mutable std::string statMemoPath_;
  mutable ZipFile::FileStatSlim statMemo_ = {};
  mutable bool statMemoValid_ = false;
  // The package documents' entries (container.xml, the OPF, the NCX, the stylesheets), noted by
  // the fingerprint walk as it passes them: their lookups, and the search for stylesheets the OPF
  // does not list, take no walk of their own. A cold open of King's Avatar walked its whole
  // central directory for the OPF, the NCX and that search, each. Kept until load() returns.
  mutable std::unique_ptr<ZipFile::KnownEntries> packageEntries_;
  // What the last load() made of the book's protection (lib/BookProtection): Plain unless its
  // encryption.xml lists AES-CBC entries. Kept as the raw value of book_protection::OpenResult.
  uint8_t protection_ = 0;
  // encryptionManifest()'s answer: -1 not asked yet. The fingerprint walk notes the entry only
  // the first time it runs for this instance, so a second load() would otherwise walk again.
  mutable int8_t hasEncryptionXml_ = -1;
  // getSpineIndexForTextReference's answer once looked up; -1 until then.
  mutable int textReferenceSpine_ = -1;
  // book.bin answers the reader asks again for every page it draws, and that do not change while the file is loaded:
  // the book's size and two cumulative sizes for its progress (calculateProgress, twice a page), the chapter's TOC
  // index and entry for its title. They were 18 book.bin lookups a page turn, two seeks each (X3, 2026-11-13).
  // Forgotten whenever the metadata is loaded again (forgetMetadataMemos).
  struct CumulativeSizeMemo {
    int spine = -1;
    size_t size = 0;
  };
  mutable size_t bookSizeMemo_ = SIZE_MAX;
  mutable CumulativeSizeMemo cumulativeSizeMemo_[2];
  mutable uint8_t cumulativeSizeMemoNext_ = 0;
  mutable int tocForSpineMemoSpine_ = -1;
  mutable int tocForSpineMemoToc_ = -1;
  mutable int tocEntryMemoIndex_ = -1;
  mutable BookMetadataCache::TocEntry tocEntryMemo_;
  // isCarriedSpine's last answers. A section load asks about its own spine and the one before it, and the reader
  // asks again as it enters, steps over or looks ahead of a spine item: a few spines at a time, never the book.
  struct CarryMemo {
    int spine = -1;
    bool carried = false;
    // A layout took it while the file could not be read (carriedSpineForLayout): it stands for the session, and a
    // later answer takes another slot while one is free.
    bool settled = false;
  };
  mutable CarryMemo carryMemo_[4];
  mutable uint8_t carryMemoNext_ = 0;
  // isCarriedSpine and carriedSpineForLayout: the memo's answer, or HeadingCarry::decide's, remembered.
  bool carryVerdict(int spine, BuildArena* scratch, bool forLayout) const;
  void forgetMetadataMemos() const;
  // The stat of the entry at the normalised `path`, from the memo or one lookup.
  ZipFile::Lookup lookupItemStat(ZipFile& zip, const std::string& path, ZipFile::FileStatSlim* out) const;

 public:
  // A spine entry's ZIP central-directory stat, from its book.bin record: buildBookBin's walk
  // found it at the first open, so a chapter opens without looking its entry up. Without it,
  // every spine open re-ran a central-directory scan, which on a book interleaving ~1600 images
  // with its chapters (King's Avatar) dominated the compile (~215 ms a spine, measured). A record
  // the walk did not find is looked up by name. False only if the entry cannot be found at all.
  bool getSpineItemStat(int spineIndex, ZipFile::FileStatSlim* out) const;

  // Seed a fresh ZipFile over this book with the cached EOCD details (no-op
  // until the first adopt). Public so Section's EntryReader benefits too.
  void primeZip(ZipFile& zip) const;
  // Harvest the details after a successful operation on `zip`.
  void adoptZipDetails(const ZipFile& zip) const;

 private:
  // Compute (once) the ZIP content fingerprint. False when the archive is
  // unreadable — callers then skip fingerprint-based invalidation entirely.
  bool computeZipFingerprint(uint64_t* out) const;
  // Whether the archive holds META-INF/encryption.xml: the fingerprint walk's note when it made one.
  ZipFile::Lookup encryptionManifest() const;
  // Registers the book's protection with ZipFile before anything reads it (BookSession.h); false
  // when the book is protected and cannot be read. `build`: build the manifest on the first open.
  bool openProtection(bool build);
  // Enciphers the cache folder of a protected book (book_protection::encipherCache()) when it is not yet: one known
  // by its manifest, or with `probe` by its encryption.xml. False when it should be and could not be.
  bool encipherCacheIfProtected(bool probe);
  // The cover and metadata loads: registers a protection an earlier open established; never builds.
  void attachKnownProtection();
  // Both generateThumbBmp() overloads: the thumbnail at `thumbPath`, at most `width` x `height`.
  ThumbResult generateThumbAt(const std::string& thumbPath, int width, int height, bool allowExtract,
                              BuildArena* scratch, bool crop) const;
  // fingerprint.bin sidecar in the cache dir: the fingerprint the cache was
  // built from. The cache key is path-derived (see the constructor), so this is
  // what detects a different book dropped onto the same path.
  bool readStoredFingerprint(uint64_t* out) const;
  // Writes `fp` with this archive's EOCD facts and encryption flag (the record readRecordedArchive() reads).
  void writeStoredFingerprint(uint64_t fp) const;
  // The record, read from the card the first time and remembered; false when there is none.
  bool readRecordedArchive(RecordedArchive& out) const;
  // zipDetails_, from the EOCD search when no ZipFile operation has made it yet.
  void loadArchiveDetails() const;
  // Whether the record's EOCD facts are this archive's.
  bool archiveMatchesRecord(const RecordedArchive& rec) const;
  // A warm open's shortcut past the central-directory walk: when fingerprint.bin records this archive's EOCD facts,
  // its fingerprint and encryption flag are taken as this archive's. False when it cannot be taken.
  bool adoptRecordedFingerprint() const;

  // toc.retry sidecar in the cache dir: how many index builds ended without the TOC the book
  // declares, or without something the card did not give of the archive's directory: the cover's name, a
  // chapter's size (0 when there is none). book.bin is reused as it is, so without it a TOC lost to a
  // passing shortage -- the parser or its inflate ring refused on a fragmented heap -- would stay
  // lost for good.
  uint8_t readTocLossCount() const;
  void writeTocLossCount(uint8_t count) const;
  // True while a lost TOC has rebuilds left (see setLostTocRetryEnabled()).
  bool lostTocRetryDue() const;

  // Overlay a "<book>.opf" metadata sidecar onto the loaded coreMetadata, if one
  // exists. Called from every load path once coreMetadata is final — including
  // the cached ones, which is the point: the sidecar is never baked into
  // book.bin, so editing it takes effect on the next open rather than waiting
  // for the EPUB's own bytes to change. Cheap when absent (one Storage.exists).
  void applyMetadataSidecar() const;

 public:
  // Out of line: it initialises every member, about 1.5 KB of code, and GCC inlined it into a dozen of the
  // callers that open an Epub only for its cache path.
  explicit Epub(std::string filepath, const std::string& cacheDir);
  [[nodiscard]] BookFormat format() const { return formatOf(filepath); }
  // Whether KOReader can name a place in it: it does so by the documents of an archive.
  [[nodiscard]] bool hasSyncPositions() const { return format() == BookFormat::Epub; }
  // The plain text file behind it; null for a ZIP.
  [[nodiscard]] const TextBook* txtBook() const { return txt_.get(); }
  // What kind of file is at `filepath`: the extension says.
  static BookFormat formatOf(const std::string& filepath);
  // Whether a page starts at the place inside a spine item that a TOC entry names (TextFormat::headingsShareItems).
  // It is the format's to say, so no layout cache records it.
  [[nodiscard]] bool tocAnchorsStartPages() const;
  // Where the book at `filepath` keeps its cache under `cacheDir` (what getCachePath() gives), without an Epub.
  static std::string cachePathFor(const std::string& filepath, const std::string& cacheDir);
  ~Epub();
  std::string& getBasePath() { return contentBasePath; }
  // `scratch`: a region lent for the duration of the load (the secondary framebuffer, on a
  // first open). The inflate rings the OPF/NCX/nav/CSS reads need (up to 33 KB each, one at a
  // time) come from it instead of the heap, so the load never has to free the framebuffer to
  // find room -- the release + realloc that used to bracket first-open indexing was where a
  // block landing in the freed hole left the reader without its buffer (memory audit 2026-09).
  bool load(bool buildIfMissing = true, bool skipLoadingCss = false, BuildArena* scratch = nullptr);

  // Lightweight load for COVER thumbnails only: populate the cover image reference WITHOUT building
  // the spine/TOC book.bin. Uses book.bin if it already exists; otherwise does a metadata-only OPF
  // parse (OpfCacheMode::Disabled — no manifest item index, no .items.bin), which for a huge book
  // (e.g. 1732 spines) avoids both the cost and the fragile large-index build of a full load(). After
  // this, only the cover path is valid (getCoverImageCachePath / generateThumbBmp / cover extraction)
  // — the spine/TOC accessors are NOT populated. Returns false if the cover reference can't be found.
  // `scratch`: as for load(); the content.opf read takes its inflate ring from it.
  bool loadForCover(BuildArena* scratch = nullptr);
  // Why loadForCover() last returned false: true when the book simply has no cover -- its OPF was
  // read and names none (nor did the archive scan find one) -- and false when the OPF could not be
  // read at all, a failure worth retrying. The first is a structural absence, the second transient.
  bool coverKnownAbsent() const { return coverKnownAbsent_; }

  // Lightweight load for CATALOGUE METADATA only (title/author/series/seriesIndex/language), WITHOUT
  // building the spine/TOC book.bin. Same rationale and mechanism as loadForCover(): uses book.bin if
  // it already exists, otherwise does a metadata-only OPF parse (OpfCacheMode::Disabled — no manifest
  // item index, no .items.bin). After this, ONLY the metadata accessors above are valid; the spine/TOC
  // accessors and the cover path are NOT populated.
  //
  // Exists because scanning a folder for a series sequel must read series metadata from every EPUB in
  // it. Doing that with full load() calls meant one manifest/spine index build per candidate, run from
  // inside the reader with its heap still committed — the finished-book reboot on a large series folder
  // (issue #104). Cheap enough to call in a loop; still not free (one OPF parse per call), so callers
  // scanning many books should bound the candidate set first.
  // `scratch`: as for loadForCover(). The OPF inflate ring is up to 32 KB of contiguous memory, which
  // a screen holding both framebuffers may not have -- seen as "Failed to init inflate reader" on an
  // X3 with 39 KB contiguous and a 350 KB OPF.
  // useBookBin = false skips book.bin and always parses the OPF: book.bin keeps no primary author.
  bool loadForMetadata(BuildArena* scratch = nullptr, bool useBookBin = true);
  // The book's language, and whether pageProgression() is Rtl, from its book.bin, before load(): false when the cache
  // has none yet (BookMetadataCache).
  bool readCachedLanguage(std::string& language, bool& rightToLeft) const;

  // True when opening the book will trigger the (multi-second) first-open index
  // build inside load(): the spine/TOC cache (book.bin) or the compiled CSS rules
  // cache is missing, or a TOC an earlier build lost is due for a retry. Cheap
  // (file-existence checks and small sidecar reads) so callers can decide
  // whether to show a progress popup before calling load(). `skipLoadingCss` as load() will be given it:
  // that load leaves the CSS rules cache alone, there or not.
  bool needsFirstOpenIndexing(bool skipLoadingCss = false) const;
  // Every cache load() rebuilds when it is missing or of another version is present and current.
  bool indexCachesCurrent(bool skipLoadingCss = false) const;

  // A different book dropped onto the same path: the cache, keyed by the path, is the old book's (sections, CSS,
  // thumbs, what BookFonts found in it), so it is wiped, all but the reading state. True when it was. load() asks
  // first; a caller that reads the cache before load() -- the reader chooses the book's fonts from fonts.bin -- asks
  // before that. A cache from before fingerprints is adopted instead.
  bool clearCacheIfContentChanged() const;

  // Lets load() rebuild the cache when an earlier build lost the TOC the book declares (or a part of the
  // archive's directory, see readTocLossCount()), for at
  // most three builds in all, so a TOC that never parses stops costing a rebuild per open. Only
  // the reader's open turns this on: it shows the indexing popup and lends the secondary
  // framebuffer for the rebuild. The sleep screen, book info and KOReader sync also call
  // load(true, ...), for metadata, and must not re-index on the way.
  void setLostTocRetryEnabled(bool enabled) { lostTocRetryEnabled_ = enabled; }

  // Told by load(), when it builds the cache, how far the build has got: `fn(ctx, percent)` at the
  // end of the OPF pass, the TOC pass and book.bin. For the first-open popup's progress bar
  // (ReaderActivity); a load from the cache never calls it. Null clears it.
  void setBuildProgress(void (*fn)(void* ctx, uint8_t percent), void* ctx) {
    buildProgress_ = fn;
    buildProgressCtx_ = ctx;
  }

  // Sidecars above this are treated as not-a-metadata-file and ignored. A
  // Calibre metadata OPF is a couple of KB; the cap stops a stray large file
  // sharing the book's basename from being read into the heap.
  static constexpr size_t MAX_METADATA_SIDECAR_BYTES = 16384;

  // Leaves what `keep` says (BookCache.h), and the covers too when preserveThumbs is set.
  bool clearCache(BookCache::Keep keep = BookCache::Keep::Nothing, bool preserveThumbs = false) const;
  void setupCacheDir() const;
  const std::string& getCachePath() const;
  // Per-spine caches (section layouts, inflated XHTML, anchor spills) live in buckets of
  // SPINE_CACHE_BUCKET_SIZE spine items: <cache>/spines/<spineIndex / 32>/. A FAT open scans its
  // directory linearly, and the one flat sections/ directory older firmware used held two files
  // per spine item (more with layout variants): 3400+ entries on a book with 1700 spine items,
  // hundreds of directory sectors read for every section open. A bucket holds a few dozen.
  static constexpr int SPINE_CACHE_BUCKET_SIZE = 32;
  static std::string spineCacheRoot(const std::string& cachePath);
  static std::string spineCacheDir(const std::string& cachePath, int spineIndex);
  // Removes every per-spine cache, including the flat sections/ directory of older firmware.
  void removeSpineCaches() const;
  const std::string& getPath() const;
  const std::string& getTitle() const;
  const std::string& getAuthor() const;
  const std::string& getPrimaryAuthor() const;
  const std::string& getAuthorSort() const;
  const std::string& getLanguage() const;
  // The spine's page-progression-direction; Default when the book does not say.
  PageProgression pageProgression() const;
  const std::string& getSeries() const;
  const std::string& getSeriesIndex() const;
  // Read from the card at each call: the open book does not hold it. A metadata sidecar's stands before the book's own.
  std::string getDescription() const;
  // ISBN and Amazon ASIN, like the primary author not kept in book.bin: set by a fresh OPF parse
  // (loadForMetadata past book.bin) and by the metadata sidecar. Empty when the book gives none.
  const std::string& getIsbn() const;
  const std::string& getAsin() const;
  std::string getCoverBmpPath(bool cropped = false) const;
  std::string getCoverImageCachePath() const;
  // Returns the raw ZIP entry path for the cover image (empty if none).
  std::string getCoverItemHref() const;
  bool ensureCoverImageCached() const;
  // True if cover.img is already extracted, whole and a supported format (no ZIP inflate).
  bool coverImageCachedValidOnly() const;
  // True if cover.img is on disk with a complete header that is NOT a format we decode.
  // Distinguishes "not extracted yet" (retry) from "extracted, undecodable" (give up):
  // coverImageCachedValidOnly() answers false for both, which would otherwise loop forever.
  bool coverImageCachedButUnsupported() const;
  // True if cover.img is usable now. allowExtract=false never inflates — it only reports
  // whether an already-cached cover.img exists, deferring extraction to a sliced session.
  bool coverImageCachedAndValid(bool allowExtract) const;
  // True when generateCoverBmp() would return immediately because a usable BMP is already
  // cached. Needs no load() — the path is derived in the constructor — so a caller can ask
  // "is this going to be slow?" before committing to the work (the sleep screen decides
  // whether to put up a popup on that answer).
  bool coverBmpReady(bool cropped = false) const;
  bool generateCoverBmp(bool cropped = false) const;
  std::string getThumbBmpPath() const;
  std::string getThumbBmpPath(int height) const;
  std::string getThumbBmpPath(int width, int height) const;
  // Write the 0-byte "structurally absent" sentinel at a thumb path (see ThumbResult): the book
  // has no usable cover, so generateThumbBmp() stops retrying. Best-effort; ignores write errors.
  static void writeThumbSentinel(const std::string& thumbPath);
  // allowExtract=true: synchronously inflate the embedded cover.img from the ZIP if it
  // isn't cached yet (can stall for seconds on a large cover — fine for one-off callers
  // like the book-info / finished-book screens). allowExtract=false: decode ONLY an
  // already-cached cover.img and report TransientFail (no sentinel) if it's missing, so a
  // sliced extractor (ReaderActivity::beginCoverExtractSession) can do the inflate off the
  // hot loop path. The home cover loader passes false.
  //
  // A 0-byte sentinel is written ONLY for a StructurallyAbsent outcome (no cover item, or a
  // cover present but in an unsupported format). Every transient failure returns TransientFail
  // WITHOUT a sentinel so the next pass — or the next boot — retries; the caller (HomeActivity)
  // owns a session-scoped counter that promotes a repeatedly-transient book to a sentinel.
  // `scratch`: a lent region for the JPEG decoder's working memory (see JpegToBmpConverter).
  ThumbResult generateThumbBmp(int height, bool allowExtract = true, BuildArena* scratch = nullptr) const;
  // crop=false fits the whole cover inside width x height instead of filling the box and cropping
  // (the cover grids' thumbnail; the carousel's stays cropped).
  ThumbResult generateThumbBmp(int width, int height, bool allowExtract = true, BuildArena* scratch = nullptr,
                               bool crop = true) const;
  // Every size in `sizes` (width, height) that is not already a complete thumbnail, from ONE decode
  // of a JPEG cover (a PNG cover is converted once per size). Same sentinel / transient contract as
  // the single-size overload, answered for the cover as a whole: Ok when every size is complete.
  // At most JpegToBmpConverter::kMaxTargets sizes. See JpegToBmpConverter::jpegFileTo1BitBmpStreamsWithSizes.
  ThumbResult generateThumbBmps(const std::pair<int, int>* sizes, int count, bool allowExtract = true,
                                BuildArena* scratch = nullptr) const;
  // generateThumbBmps in slices (Home's cover pass): starts converting every size that is not yet a
  // complete thumbnail when the cover is a JPEG that is already cached or stored in place, and the
  // sliced converter takes it (see JpegThumbSession). Null otherwise -- nothing needed, a sentinel,
  // no cover, a PNG, not extracted yet, a DC-preview-only progressive, no memory -- with no thumbnail
  // written: the caller then runs generateThumbBmps, which gives every structural and transient
  // answer. `scratch` must stay lent, and untouched by anyone else, while the session lives.
  std::unique_ptr<CoverThumbSession> beginThumbSession(const std::pair<int, int>* sizes, int count,
                                                       BuildArena* scratch = nullptr) const;
  uint8_t* readItemContentsToBytes(const std::string& itemHref, size_t* size = nullptr,
                                   bool trailingNullByte = false) const;
  // `scratch` (optional): hosts the read buffer and the inflate ring when it has room for the largest ring, as
  // the region lent to load() does; else the heap.
  bool readItemContentsToStream(const std::string& itemHref, Print& out, size_t chunkSize, const bool* stop = nullptr,
                                BuildArena* scratch = nullptr) const;
  // The same for a spine item, opened through its stat (getSpineItemStat): no lookup by name, which walks the
  // central directory, for a caller that reads many of them. At most its first `outputCap` bytes (0: all). It reads
  // through `scratch` when it has spineReadScratchBytes() of that read left, else through the heap.
  bool readSpineItemToStream(int spineIndex, Print& out, const bool* stop = nullptr, BuildArena* scratch = nullptr,
                             size_t outputCap = 0) const;
  // What a read of `readBytes` (0: of any size) takes of a lent region: the read buffer and an inflate ring for that
  // much output, with their alignment.
  static size_t spineReadScratchBytes(size_t readBytes);
  // Where the OPF package document sits inside the book, read from META-INF/container.xml without
  // loading anything else: for handing the OPF out as it is, sidecar or not (the web interface's
  // Details dialog reads a book's own metadata from it).
  bool contentOpfPath(std::string* out) const { return findContentOpfFile(out); }
  // What the package document says of the book itself, read from the archive with nothing cached and no manifest
  // parsed. `scratch` hosts the reads as in readItemContentsToStream(), `parserState` the parser's
  // (SaxParser::stateBytes()); without them, the heap. False when it cannot be read, or the heap has no room.
  bool readPackageMetadata(PackageMetadata& out, BuildArena* scratch = nullptr, void* parserState = nullptr) const;
  // Read up to maxBytes decompressed bytes from a ZIP entry — no SD write, header-only use.
  size_t readItemHeaderBytes(const std::string& itemHref, uint8_t* outBuf, size_t maxBytes) const;
  // Arena bytes one extractItemToFile() needs to keep its inflate ring off the heap:
  // a 1 KB read buffer plus the worst-case 32 KB ring (the entry size is not known until
  // open(), so budget the cap). Callers gate on image_scratch::canServe(this).
  static constexpr size_t EXTRACT_RING_BYTES = 33 * 1024;
  // Staging buffer for an extract's SD writes. See BufferedExtractSink in the .cpp for the
  // device measurement behind it; 4 KB is eight sectors, which is where SdFat's multi-sector
  // path starts paying off, and small enough to come out of the heap when there is no arena.
  static constexpr size_t EXTRACT_WRITE_BUFFER_BYTES = 4 * 1024;
  // The ring and the write buffer: what an extract needs from the arena to run entirely off the heap.
  static constexpr size_t EXTRACT_ARENA_BYTES = EXTRACT_RING_BYTES + EXTRACT_WRITE_BUFFER_BYTES;

  // Extract a ZIP entry to a local SD file. Used for lazy image extraction at render time.
  //
  // arena (optional): carve the read buffer and the inflate ring out of it rather than the
  // heap. The ring is up to 32 KB CONTIGUOUS and is the first thing to fail on a fragmented
  // heap — measured on X4 at contig=13300, "Failed to init inflate reader" turned into
  // "Lazy extraction failed" and the page rendered with no image at all. Falls back to the
  // heap path if the arena cannot serve the reader, so a tight arena never turns a working
  // extraction into a failed one. See docs/memory-allocation-strategy.md §4 (class D).
  // `heapRetry` false: an arena that cannot serve the reader fails the extract instead, for a caller that would rather
  // come back later than have the ring on the heap now.
  bool extractItemToFile(const std::string& itemHref, const std::string& destPath, BuildArena* arena = nullptr,
                         bool heapRetry = true) const;
  // `exact`, when given: false when the size is the estimate ZipFile gives for an encrypted entry
  // whose manifest names none (ZipFile::hasExactSize); a caller comparing sizes checks it.
  bool getItemSize(const std::string& itemHref, size_t* size, bool* exact = nullptr) const {
    return lookUpItem(itemHref, size, exact) == ZipFile::Lookup::Found;
  }
  // The same for a caller that keeps what follows from a missing item: a card that did not answer is none.
  ZipFile::Lookup lookUpItem(const std::string& itemHref, size_t* size, bool* exact = nullptr) const;
  // What the last load() made of the book's protection; Plain for a plain book.
  book_protection::OpenResult protectionResult() const;
  // Byte range of an item's raw data inside the EPUB, valid ONLY when the ZIP stores that entry
  // uncompressed (method 0). Lets a decoder read the entry in place instead of extracting it to
  // SD first -- worth ~3.4 s on an 857 KB cover, which is pure copying at ~255 KB/s.
  //
  // Returns false for a deflated entry, and it must: the bytes there are DEFLATE, not the file,
  // and streaming them into a decoder that inflates again would need two 32 KB uzlib rings live
  // at once -- more contiguous heap than this device has. Already-compressed formats (PNG, JPEG)
  // are commonly stored, which is exactly where the copy hurts most.
  bool getStoredItemRange(const std::string& itemHref, uint32_t* offset, uint32_t* size) const;

  // Drop the loadForCover() memo (see Epub.cpp). Call when a cover-loading burst is over; the
  // memo holds one book's metadata and is otherwise replaced as the next book is queried.
  static void clearCoverMetadataMemo();

 private:
  // Open the cover image for decoding straight out of the EPUB, positioned at its first byte,
  // when the ZIP stores that entry uncompressed. False for a deflated entry (or no cover), which
  // leaves the caller extracting cover.img as before. `offset` receives the entry's position, to
  // rewind to after sniffing the format.
  bool openStoredCoverInPlace(FsFile& out, uint32_t* offset) const;

 public:
  bool getSpineItemInflatedSize(int spineIndex, size_t* size) const;
  // What a section build has to inflate for the chapter, which sizes its ring: 0 where that is nothing (a TXT) or not
  // known.
  size_t bytesToInflate(int spineIndex) const;
  BookMetadataCache::SpineEntry getSpineItem(int spineIndex) const;
  BookMetadataCache::TocEntry getTocItem(int tocIndex) const;
  int getSpineItemsCount() const;
  // The nesting levels of the entries [first, first + count), one byte each: getTocItem()'s, without their texts and in
  // one pass over the card. False when it did not give them.
  bool readTocLevels(int first, int count, uint8_t* levels) const;
  int getTocItemsCount() const;
  int getSpineIndexForTocIndex(int tocIndex) const;
  int getTocIndexForSpineIndex(int spineIndex) const;
  // True when spine item `spine` holds only its chapter's heading (or nothing), which the next item's layout takes in
  // at the top of its first page, so it has no page of its own (HeadingCarry). False too while that cannot be told (a
  // file it must read could not be): the answer is not remembered then, and the next call asks again.
  // `scratch`: a region the scan may take its inflate ring from (a build's lent one), else the heap (HeadingCarry).
  bool isCarriedSpine(int spine, BuildArena* scratch = nullptr) const;
  // The answer a layout takes (Section::carriedAwayOf, carriesPreviousOf): isCarriedSpine's, except that one that
  // cannot be told is remembered as not carried for the rest of the session. The heading file's own layout and the next
  // file's then agree whatever the heap does between the two questions: asked again once the heap was back, a heading
  // file laid out on a page of its own was taken into the next file's first page too, and showed twice (#822).
  bool carriedSpineForLayout(int spine, BuildArena* scratch = nullptr) const;
  bool hasReliableToc() const;
  void setSyntheticTocFallbackEnabled(bool enabled) { syntheticTocFallbackEnabled = enabled; }
  size_t getCumulativeSpineItemSize(int spineIndex) const;
  int getSpineIndexForTextReference() const;
  // The spine item with the most inflated bytes, the book's likeliest running text (BodySize); -1 for none.
  int getLargestSpineIndex() const;

  size_t getBookSize() const;
  // How far through the book a point `inSpine` of the way through spine item `currentSpineIndex` lies, weighed by
  // the items' inflated bytes.
  ProgressPpb calculateProgress(int currentSpineIndex, ProgressPpb inSpine) const;
  CssParser* getCssParser() const { return cssParser.get(); }
  // Load (or build) the image manifest. Call after load() when images will be rendered.
  // Skipping this is valid for text-only or placeholder rendering modes.
  void loadImageManifest();
  // Non-const: section indexing resolves + caches new image dimensions through it.
  EpubImageManifest* getImageManifest() { return imageManifest.get(); }
  const EpubImageManifest* getImageManifest() const { return imageManifest.get(); }
  // See EpubImageManifest::releaseMemory(); loadImageManifest() brings it back.
  void releaseImageManifest() {
    if (imageManifest) imageManifest->releaseMemory();
  }
  // End-of-build hook: walk any image whose header read was deferred mid-parse (see
  // EpubImageManifest::resolvePending), then flush newly-resolved dimensions to images.bin.
  // Returns true when at least one deferred image was resolved — i.e. a build that degraded
  // an image to alt text would now come out clean, so the caller can rebuild it.
  // walkArena: an idle build arena (the borrowed secondary framebuffer) to carve the walk's ring
  // from, or nullptr to use the heap — see EpubImageManifest::resolvePending.
  bool persistImageManifest(BuildArena* walkArena = nullptr) {
    if (!imageManifest) return false;
    const bool resolvedDeferred = imageManifest->resolvePending(walkArena, getPath()) > 0;
    imageManifest->persistIfDirty(walkArena);
    return resolvedDeferred;
  }
  // The spine item a href leads to. `href` is relative to `linkBase`, the folder (a book path ending in '/') of the
  // document that holds the link; empty for one at the archive's root. The item at the path the href names wins, then
  // the item at the href as written (a link that names a book path, against the spec), then the first item with its
  // filename (a nav document linking relative to another folder). -1 for none, and for an anchor-only href.
  int resolveHrefToSpineIndex(const std::string& href, std::string_view linkBase = {}) const;
  // The spine item at a book path, as the page list stores it: not an address any more, so nothing is decoded. Then the
  // first item with its filename; -1 for none.
  int getSpineIndexForPath(const std::string& path) const;
  // The spine item a link in spine item `fromSpineIndex` leads to: that item for an anchor-only href ("#n1"), else
  // resolveHrefToSpineIndex against that item's folder. What the reader follows a tapped or listed link with.
  int resolveLinkToSpineIndex(const std::string& href, int fromSpineIndex) const;

  // Printed-page list (from NCX <pageList> / EPUB 3 nav page-list / EPUB 2.01 page-map.xml).
  // One entry per printed-page anchor: spine href + fragment id + visible label.
  struct PrintedPageEntry {
    std::string href;
    std::string anchor;
    std::string label;
  };
  // Printed-page navigation accessors, all reading <cachePath>/pagelist.bin. They STREAM the file
  // one entry at a time rather than materialising the list: the full list is ~72 B/entry (~200 KB
  // for a long book), and reserving that as a single contiguous block aborts the firmware (uncaught
  // bad_alloc, -fno-exceptions) when a menu is opened while the heap is fragmented by an in-flight
  // section build — the tag 2.05 "Confirm reboots on a huge chapter" crash. Numeric labels match
  // the reader's parsePrintedPageLabel rule (non-empty, all digits, <= 999999).

  // True when at least one entry has a numeric label. Short-circuits on the first match — used to
  // decide whether the reader menu offers "Go to printed page".
  bool hasNumericPrintedPages() const;
  // Fills [minLabel, maxLabel] with the numeric-label range (inclusive). Returns false and leaves
  // the outputs untouched when the book has no numeric labels.
  bool getPrintedPageLabelRange(int& minLabel, int& maxLabel) const;
  // Returns the first entry whose numeric label equals target (file order), or nullopt.
  std::optional<PrintedPageEntry> findPrintedPageByLabel(int target) const;

 private:
  // Whether `image`, the open cover.img, is a picture we decode and all of it.
  bool coverImageWhole(FsFile& image) const;
  // One extraction attempt. arena==nullptr is the historical heap path (readItemContentsToStream);
  // non-null streams through ZipFile::EntryReader, which carves its buffers from the arena.
  // Removes a partial destination file on failure, so the caller can simply retry.
  bool extractItemToFileOnce(const std::string& itemHref, const std::string& destPath, BuildArena* arena) const;
  // Drain one ZIP entry into `out` through an arena-backed EntryReader.
  bool readItemContentsToStreamWithArena(const std::string& itemHref, Print& out, BuildArena* arena,
                                         const bool* stop) const;
  // Drains an opened reader into `out` until the entry ends or `*stop` is set; `what` names it in the log.
  static bool drainEntry(ZipFile::EntryReader& reader, Print& out, const bool* stop, const char* what);
  // Set for the duration of load() / a cover session: readItemContentsToStream takes its inflate
  // ring from here when the region has room, else from the heap as before. Not owned.
  BuildArena* loadScratch_ = nullptr;
  bool coverKnownAbsent_ = false;  // see coverKnownAbsent()

  // Streams pagelist.bin at path into visit(href, anchor, label) per entry; visit returns false to
  // stop early. The single place that knows the on-disk format, so no caller reserves the whole
  // list. Silently no-ops when the file is absent or unreadable.
  static void streamPrintedPageEntries(
      const std::string& path,
      const std::function<bool(const std::string&, const std::string&, const std::string&)>& visit);
};
