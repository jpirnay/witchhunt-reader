#pragma once
#include <ChunkedVector.h>

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "BackupFontSet.h"
#include "BlockFontFamilies.h"
#include "BodySize.h"
#include "Epub.h"
#include "FlowContext.h"
#include "FontSizeLadder.h"
#include "ParagraphIndent.h"
#include "SpinePageIndex.h"

class Page;
class GfxRenderer;
class ChapterHtmlSlimParser;
class CssParser;
class BuildArena;
struct PagePreview;
namespace serialization {
class BufferedFileWriter;
}

#ifdef SECTION_SETUP_FAULT_INJECTION
// Host tests only (firmware never defines it): which of the build setup's allocations are refused as if the heap were
// out (Section::runBuildSetup: the chapter parser, the TOC anchor pool in the arena, the same on the heap), and where
// the last pool came from. Inert until a test sets a flag.
struct SectionSetupFaults {
  enum class PoolSource { None, Arena, Heap };
  bool refuseParser = false;
  // Stands in for a board that builds in PSRAM (the pool may then live in the region); the host has no PSRAM macro.
  bool poolInRegion = false;
  bool refuseTocPoolArena = false;
  bool refuseTocPoolHeap = false;
  PoolSource lastPoolSource = PoolSource::None;
  size_t lastPoolBytes = 0;
};
inline SectionSetupFaults& sectionSetupFaults() {
  static SectionSetupFaults faults;
  return faults;
}
#endif

class Section {
 public:
  // What a build whose file does not take its place at once (holdBeside()) leaves to be done: which files, by the keys
  // in their names. Numbers alone: the caller keeps it while the memory the build ran in goes back to the display, and
  // a path taken from the heap during the build would lie in the middle of that.
  struct Held {
    int spine = -1;
    uint32_t file = 0;   // the new file's key
    uint32_t other = 0;  // that of the chapter's file with the book's style, which goes for this one without
    bool moves = false;  // the new file is beside the one it replaces, not under its own name yet
    bool drops = false;  // `other` is there
    bool stays = false;  // the one it would replace could not be read, and is not replaced unseen
  };

  // Forward-declared so the by-reference build/hash API below can name it; defined fully below.
  struct BuildParams;

 private:
  // Page byte-offsets, one per page: the build appends one per laid-out page, and a book that is
  // one XHTML file runs to thousands. Chunked rather than a std::vector so that growing it past
  // the build's reserve never asks for one ever-larger block (and aborts when it is not there):
  // chunks of at most 256 entries, 1 KB, each allocated nothrow. 10000 is
  // Page::MAX_PAGES_PER_SECTION (static_assert in Section.cpp).
  using PageLut = ChunkedVector<uint32_t, 16, 256, 10000>;

  std::shared_ptr<Epub> epub;
  const int spineIndex;
  GfxRenderer& renderer;
  std::string filePath;
  FsFile file;
  PageLut lut;  // Cached page byte-offsets; loaded once, avoids per-page LUT seek
  // Where the LUT sits in the cache file when `lut` could not be held (no heap block for it on a
  // long single-file book): page loads then read their offset from the file. 0 otherwise.
  uint32_t lutFileOffset_ = 0;
  // The window page loads read through (serialization::BufferedFileReader). A page is a few hundred small fields, and
  // each was a card call of its own: ~180 reads, 2.8 ms a load on the X3, three loads a turn. One sector, kept with the
  // section rather than taken per load; both loads run under the render lock, which `file` needs anyway.
  uint8_t pageReadWindow_[512]{};
  // See layoutFingerprint(). 0 until a load or a build names the variant, and again once the cache is cleared.
  uint32_t layoutFingerprint_ = 0;
  bool truncatedCache = false;
  // The pages end where the heap ran out, where the chapter's text could not be read on, or at another stop that is not
  // the book's (isCutForHeap). Persisted in the status byte (kStatusCutForHeap).
  bool cutForHeap_ = false;
  bool triedAgain_ = false;   // so it was, and the chapter has been built again since (noteCutTry)
  bool cardRefused_ = false;  // see cardRefused()
  bool hasNoText_ = false;    // see hasNoText()
  bool breaksBeforeItsText_ = false;
  bool embeddedStyleFallback = false;
  // Set by the last build when CssParser hit its own low-heap mode mid-parse
  // (lowHeapSkips > 0): some elements were cached without their styles. The cache is
  // usable but visually degraded; background callers discard it so the foreground
  // blocking path (more headroom) rebuilds it clean. Persisted in the status byte
  // (kStatusCssDegraded) and reloaded by loadSectionFile(), so a blocking build that came
  // out degraded -- the one path that used to write the result without looking -- is
  // rebuilt once on a later entry instead of standing for the life of the cache.
  bool cssLowHeapDegraded_ = false;
  // Set by the last build when a table row was emitted as paragraphs instead of a grid
  // (ChapterHtmlSlimParser::tableRowDegraded). Same persistence and rebuild policy as the
  // CSS flag: the pages are usable, the layout is what the heap allowed.
  bool tableRowDegraded_ = false;
  // Set by the last build when a shaped-script run was laid out unshaped
  // (ChapterHtmlSlimParser::shapingDegraded). Same persistence and rebuild policy as the table-row flag.
  bool shapingDegraded_ = false;
  // What the last build counted for the book's body size (bodySizeSample).
  BodySize::Sample bodySizeSample_;
  // Set by the last build when a fixed-capacity limit changed its output (ChapterHtmlSlimParser::
  // capOverflowFlags, or a page past Page::MAX_ELEMENTS). Deterministic -- a rebuild would hit
  // the same limit -- so it is persisted (kStatusSimplified) for the reader to say so, not to
  // rebuild on.
  bool simplified_ = false;
  // Set by the last build when its inline-footnote resolve pass could not complete (OOM, an
  // unreadable note document). The pages are cached under a "previews on" property hash — see
  // EpubReaderActivity::makeSectionBuildParams — but the notes this spine points at never made
  // it into the store, so those markers stay plain. Background callers discard such a result and
  // leave the spine to the foreground path. The file it makes is marked with the shaping bit.
  bool footnotePreviewsUnresolved_ = false;
  // Set by the last build when an image was dropped to alt text because the heap gate refused
  // its header read. The pages are cached under the same property hash as a complete build, so
  // the missing image would otherwise be permanent — background callers discard instead.
  bool imageHeaderDegraded_ = false;

  // Between a build's sweep (evictOldVariants()) and its end: the card has no file of this chapter in the layout asked
  // for, with the book's style or without. False too when nobody looked.
  bool nothingThere_ = false;
  // The last build left a file where there was none, or beside one that stays (keepBuild()): discardBuild() may remove
  // it. Said for that alone, as after a load or a build that failed `filePath` can name a file that is to stay.
  bool madeFile_ = false;
  bool holdBeside_ = false;  // holdBeside()
  bool tryMarked_ = false;   // beginTry()'s mark is on the card, and the try has not come to its end

  Held held_;

  // Changes the status byte of the loaded file on the card. False when the card does not take it.
  bool markFile(uint8_t set, uint8_t clear);
  // Records this spine's page count in the book's SpinePageIndex under `requestedHash`. No-op for
  // a truncated or empty section.
  void recordPageCount(uint32_t requestedHash) const;
  bool carriesPrevious(const BuildParams& p) const;
  bool carriedAway(const BuildParams& p) const;
  // A carried item: no page and no file, its SpinePageIndex entry marked (recordCarried). What loadSectionFile and a
  // build make of it.
  void becomeCarried(const BuildParams& p);
  void writeSectionFileHeader(int fontId, TextScale lineCompression, bool extraParagraphSpacing,
                              uint8_t paragraphAlignment, uint16_t viewportWidth, uint16_t viewportHeight,
                              bool hyphenationEnabled, bool embeddedStyle, bool bionicReadingEnabled,
                              uint8_t imageRendering, VerticalText verticalText, bool codeStyle);
  uint32_t onPageComplete(std::unique_ptr<Page> page, serialization::BufferedFileWriter& out);

  struct TocBoundary {
    int tocIndex = 0;
    uint16_t startPage = 0;
  };
  std::vector<TocBoundary> tocBoundaries;
  int tocEntriesEnd_ = 0;  // with boundaries: the TOC's first entry past those of this file
  // The printed-page labels in the section file: how many, and where the first of them is. They stay there, for a
  // chapter that is the whole book has one for each printed page (28 KB for 1,000 of them, in one block).
  uint32_t pageLabelMap_ = 0;
  uint16_t pageLabelCount_ = 0;
  // What a page's status bar says of them: the first and the last label on it, and the nearest one up to its end.
  struct PageLabels {
    uint16_t page = 0;
    std::string first;
    std::string last;
    std::string nearest;
  };
  // Of the page on screen and the one drawn ahead: asked for at every drawing of the bar, and read once.
  mutable std::array<std::unique_ptr<PageLabels>, 2> pageLabels_;
  mutable uint8_t pageLabelsNext_ = 0;  // the one replaced next
  // The vertical-text request the section was built or loaded with (BuildParams::verticalText), and whether the build
  // set it vertical-rl (kStatusVertical): what flowContext() is made of. Here, in the padding before buildState_.
  VerticalText request_ = VerticalText::Off;
  bool vertical_ = false;
  // The answer this section's load or build took to whether its layout takes in the heading file before it
  // (carriesPrevious; carriesHeadingFile). In the same padding.
  bool carriesHeading_ = false;

  // whole: not a chapter cut short. False, and no boundaries, where the card refuses the ids.
  bool buildTocBoundariesFromFile(FsFile& f, bool whole);
  // The page of an id, from the one the finished file has for it.
  uint16_t pageOfId(uint16_t recorded, bool whole) const;
  void findPageLabelMap(FsFile& f);
  void forgetPageLabels();
  // Null where the chapter has none, and where the card does not give them: nothing is kept of that.
  const PageLabels* pageLabelsOf(uint16_t page) const;
  // The labels of `page` among the `count` at the file's position; none where one is not read.
  static std::optional<PageLabels> readPageLabels(FsFile& f, uint16_t count, uint16_t page);

  // Live state of an in-progress section build, shared by the blocking path and the
  // sliceable stepSectionBuild() path. Holds exactly the locals that must survive across
  // build phases (and, for the sliced path, across loop ticks). Declared here but defined
  // in Section.cpp so the heavy parser type stays out of this header.
  struct BuildState;
  // In-flight incremental build, owned across stepSectionBuild() calls. Null when no build
  // is live. Heap-owned so the visitor's &lut capture stays stable across ticks.
  std::unique_ptr<BuildState> buildState_;
  // notePageWithoutPictures(): page index + 1, 0 for an empty slot, written round-robin.
  static constexpr size_t kPagesWithoutPicturesKept = 16;
  std::array<uint16_t, kPagesWithoutPicturesKept> pagesWithoutPictures_{};
  uint8_t pagesWithoutPicturesNext_ = 0;
  void forgetPagesWithoutPictures();
  // See setExternalBuildScratch. Not owned; must outlive any active build.
  BuildArena* externalScratch_ = nullptr;
  // See setPagePreview. Not owned.
  PagePreview* preview_ = nullptr;
  // Outcome of one phase method. Mostly maps to BuildStep: More means the phase yielded
  // mid-way after spending its time budget; RetryNoCss asks the entry function to tear the
  // state down and restart from setup with embeddedStyle=false.
  enum class BuildPhaseResult : uint8_t { Ok, More, Done, Failed, RetryNoCss };
  // Phase methods. Each operates on the shared BuildState and is purely linear (the
  // CSS/heap fallback recursion lives in the entry function, not here), which is what lets
  // them be called either back-to-back (blocking) or with Parse re-entered across ticks.
  BuildPhaseResult runBuildSetup(BuildState& st);
  // Resolves the spine's ZIP stat (inflated size) into the build state once; setup and the
  // parse's EntryReader::open reuse it. False when the entry cannot be sized at all.
  bool resolveSpineStat(BuildState& st);
  // True when the book-keyed inflated-XHTML cache for this spine exists with the expected size,
  // i.e. runBuildParse will feed the parser from it and never needs an inflate ring.
  bool htmlCacheReusable(const BuildState& st) const;
  // Whether `html` is all of the chapter's, `size` bytes long; of a TXT, whose HTML says itself where it ends, sets it.
  bool isWholeHtml(FsFile& html, size_t& size) const;
  // Starts writing a TXT chapter's HTML from its text, where a ZIP entry would be inflated. False on an error; logged.
  bool beginTxtHtml(BuildState& st);
  // Whether footnote markers are to show their notes, in a book that can have them.
  bool expandsNotes(const BuildState& st) const;
  // Feeds the chapter XHTML to the parser. budgetMs == 0 (blocking path): streams the
  // ZIP entry directly and consumes it in one call. budgetMs != 0 (sliced path): runs in
  // two budget-sliced phases — (a) inflate the entry to a temp SD file, release all ZIP
  // state, then (b) feed the parser from that file — so the inflate ring and the layout
  // working set are never live at the same time. Returns More when over budget, with the
  // live state retained in BuildState for the next call.
  BuildPhaseResult runBuildParse(BuildState& st, uint32_t budgetMs);
  BuildPhaseResult runBuildFinalize(BuildState& st);
  // The next piece of a page preview's source into chunkBuf (BuildState::previewStage): the document up to its <body>
  // tag, the start tags of the elements open at the page's start, the text from there on. 0 at the end, < 0 on a read
  // error.
  int readPreviewSource(BuildState& st);
  // About how much of the chapter a build lays out, for the tables it sizes by it.
  size_t sourceBytes(const BuildState& st) const;
  // The carried heading file's XHTML banked beside its own spine's, as its build would leave it, and where its body's
  // content lies in that copy (BuildState::Carry). Between the extraction and the parse; the file is 4 KB at most.
  bool prepareCarry(BuildState& st);
  // Scopes the book's CSS to the stylesheets the chapter links (and the carried heading file), from the head of its
  // XHTML on the card, before the parser's setup makes the first style lookup. False when the file cannot be rewound.
  // Then loads the rules of a long stylesheet, when the chapter links it.
  bool scopeStylesheets(BuildState& st);
  bool readStylesheetScope(BuildState& st);
  // Runs between the parse phases, once the spine's inflated XHTML is on SD and no ZIP state is
  // live: makes sure every note this spine references has its text in the book's preview store,
  // then points the visitor at it. Never fails the build — see the definition.
  bool beginInlineFootnotePreviewResolve(BuildState& st);
  void finishInlineFootnotePreviewResolve(BuildState& st);

  // Open the section file and seek to the first paragraph LUT entry, validating the header
  // and LUT bounds against fileSize. On success, returns true with `outLutStart` set to the
  // byte offset of the first entry (just past the count) and `outCount` to the entry count.
  // Caller is responsible for closing `outFile`. Returns false on any I/O or validation error.
  bool readParagraphLutHeader(FsFile& outFile, uint16_t& outCount, uint32_t& outLutStart) const;

  // Calculates a stable hash for the render properties in a BuildParams (the cache-variant key).
  // Used to suffix cache files so multiple variants can coexist safely without constant recompilation.
  static uint32_t calculatePropertyHash(const BuildParams& p);

  // Computes the active file path for this section based on rendering properties
  std::string getSectionFilePath(uint32_t propertyHash) const;
  std::string getPreviewFilePath() const;
  // Path of the book-keyed unzipped-HTML cache for this spine: the inflated XHTML keyed on the
  // spine alone (NOT on render properties), so it is reused across settings changes and rebuilds
  // to skip ZIP inflation. Adapted from crosspoint-reader PR #2452 by GitHub user itsthisjustin.
  std::string getSectionHtmlCachePath() const;
  // Where the parser puts the chapter's ids and printed pages as it finds them, for the length of a build
  // (ChapterHtmlSlimParser::setMarkSpillPath).
  std::string getMarkSpillPath() const;
  // Appends the map of the chapter's ids, or of its printed pages' numbers, each with the page its mark is on.
  enum class MarkText : uint8_t { Id, Label };
  bool copyMarks(serialization::BufferedFileWriter& out, const ChapterHtmlSlimParser& visitor, MarkText what) const;
  // Computes the image base path for extract images related to this specific section variant
  // Directory prefix for extracted source images. Content-keyed by the caller (see
  // ChapterHtmlSlimParser), so one extraction serves every layout variant.
  std::string getImageBasePath() const;
  // Garbage collection before a build of `p`: keep only the most recent N variants per chapter, and nothing a power cut
  // left. Finds out about nothingThere_ on the way.
  void evictOldVariants(const BuildParams& p);
  // One try of loadSectionFile(): the layout with the book's style, or the one without it where there is no file of the
  // first or `plainOnly` says so. `refused`: the card did not give the file it opened.
  bool loadLayout(const BuildParams& p, bool plainOnly, bool& refused);
  // The end of a build, its file closed: whether it is kept, under its name from then on. Not where the chapter was the
  // better one before (it was whole and this is not, or had pages, pictures or styles this one lacks), or when the card
  // refuses: the new file is gone then, and the one there was is as it was.
  bool keepBuild(const BuildState& st, uint8_t status);

 public:
  // Naming convention behind getSectionHtmlCachePath(), exposed so code that does not own a
  // Section can find a spine's inflated XHTML — FootnotePreviews reads it instead of
  // re-inflating the ZIP entry. Says nothing about whether the file exists or is complete;
  // callers must validate its size against the spine's inflated size, as the builder does.
  static std::string sectionHtmlCachePath(const std::string& bookCachePath, int spineIndex);

  // The page counts recorded for spines [first, last] under `p` (see SpinePageIndex), so the
  // reader can count a chapter split over several spine items without opening their caches.
  static SpinePageIndex::Totals indexedPageTotals(const std::string& bookCachePath, const BuildParams& p,
                                                  int spineCount, int first, int last, int current);

  uint16_t pageCount = 0;
  int currentPage = 0;

  // What this section's page numbers are counted in: the cache variant it was loaded or is built as (the no-CSS one
  // when it fell back to that, the one carrying the heading file before it when it does), under this section format.
  // Two sections of a chapter with the same fingerprint lay its pages out alike, so a page number saved with it (a
  // starred page, BookmarkStore) stands while it is unchanged. 0 while the section has neither loaded nor started a
  // build. The page count is not part of it: a build in progress knows it only at the end.
  uint32_t layoutFingerprint() const { return layoutFingerprint_; }
  // Whether the book is a text file (isTextFile()).
  [[nodiscard]] bool isOfTxt() const;
  // The fingerprint a section loaded or built from `p` gets, short of the no-CSS fallback only a load finds out about.
  static uint32_t layoutFingerprintFor(const BuildParams& p);
  // The same for spine item `spineIndex` of `epub`, which may carry the heading file before it (HeadingCarry).
  static uint32_t layoutFingerprintFor(const Epub& epub, int spineIndex, const BuildParams& p);
  // HeadingCarry under the reader's vertical request (never under one that is not Off): spine item `spineIndex` holds
  // only its chapter's heading and has no page of its own, the next item's first page showing it (carriedAwayOf); or
  // the item before it is such a file, which its layout takes in (carriesPreviousOf). The Epub decides
  // (isCarriedSpine) and remembers its last answers.
  // `scratch`: where a heading file not banked yet may be inflated for the answer (HeadingCarry::scanSpine).
  static bool carriedAwayOf(const Epub& epub, int spineIndex, VerticalText request, BuildArena* scratch = nullptr);
  static bool carriesPreviousOf(const Epub& epub, int spineIndex, VerticalText request, BuildArena* scratch = nullptr);
  // The section file format (SECTION_FILE_VERSION). What its offset table counts (VisibleText.h) is the book's source,
  // whatever the layout; a firmware with another format may count it otherwise, so a visible-text offset saved for
  // later (a starred page's, BookmarkStore) is good while this is the format it was counted under.
  static uint8_t formatVersion();

  // Render parameters that determine a section-cache variant. Bundles the long argument
  // list shared by loadSectionFile / createSectionFile / stepSectionBuild so a resumable
  // build can carry them across slices without re-passing ten arguments each call.
  struct BuildParams {
    int fontId = 0;
    TextScale lineCompression;
    // Book's style line spacing (LineSpacing.h): a block's CSS line-height, in ems of lineHeightEmPx, sets its pitch,
    // never below this compression. 0 = off. Hashed only when on, so the variants without it keep their key.
    TextScale bookLineHeightFloor = TextScale::fromRaw(0);
    uint16_t lineHeightEmPx = 0;
    bool extraParagraphSpacing = false;
    uint8_t paragraphAlignment = 0;
    // The reader's Paragraph Indent, a stored ParagraphIndent (ParagraphIndent.h). Hashed only when not Book's Style,
    // so the layouts made before the setting existed keep their key.
    uint8_t paragraphIndent = static_cast<uint8_t>(ParagraphIndent::FromBook);
    uint16_t viewportWidth = 0;
    uint16_t viewportHeight = 0;
    bool hyphenationEnabled = false;
    // The book's hyphenation patterns (Hyphenator::layoutKey): 0 for those the image carried before hyphenation
    // packs, else the pack's CRC, or a key for none. Hashed only when not 0, so the layouts made with the image's
    // patterns keep their key; a pack installed, changed or missing gets a layout of its own. 0 with hyphenation off:
    // such a layout breaks by the patterns only a word wider than the whole line (ParsedText's fallback), so it keeps
    // its cache through a pack's install, update or removal rather than laying out every chapter again, and that
    // rare word keeps the break it was laid out with until the chapter is built again for another reason.
    uint32_t hyphenationLayoutKey = 0;
    // Widow and orphan control (ChapterHtmlSlimParser::keepTogetherBreak), the reader's "Avoid Widows & Orphans".
    // Hashed only when off, so the variants laid out with it keep their key. A vertical section ignores it.
    bool widowOrphanControl = true;
    bool fontSizeNormalization = true;
    // The size of the book's running text in percent of the reader's (BodySize::read): with fontSizeNormalization
    // and embeddedStyle on, the book's sizes are taken relative to it (ChapterHtmlSlimParser::setBodySizePct).
    // Hashed only when it does that, so a book whose text is at the reader's size keeps its key.
    uint8_t bodySizePct = 100;
    // The book's body size is not known yet (BodySize::read gives 0): with fontSizeNormalization and embeddedStyle on,
    // the build also counts its running text by size, for bodySizeSample(). Not hashed: it changes no layout.
    bool measureBodySize = false;
    bool embeddedStyle = false;
    bool bionicReadingEnabled = false;
    bool inlineFootnotePreviews = false;
    // Code is set apart (ChapterHtmlSlimParser::setCodeStyle): a bar beside a <pre>, its wrapped lines hung in, a frame
    // around an inline <code>. Off for every book so far. Hashed only when on, so a layout without it keeps its key.
    bool codeStyle = false;
    uint8_t imageRendering = 0;
    // The reader's request for the book, Off for a language never set vertically (FlowContext::requestFor); hashed
    // only when not Off, so a horizontal variant keeps its key. Beside imageRendering, in its padding.
    VerticalText verticalText = VerticalText::Off;
    // Sibling-size ladder derived from the body font (see FontSizeLadder). Not part of the
    // property hash: it is a deterministic function of fontId, which is already hashed.
    // Default (empty) = scale-only fallback, the right behavior for SD fonts.
    FontSizeLadder fontSizeLadder;
    // The book's other font families (Publisher Fonts' Accents and All Text), or nullptr. Hashed when it has any and
    // the book's style is in use; empty, a book is laid out as without it. The caller's table, read when a build
    // starts: it must outlive the build (the reader keeps it as a member). A pointer, so the params stay small on
    // the stacks that copy them.
    const BlockFontFamilies* fontFamilies = nullptr;
    // Where the characters the body font (or one of `fontFamilies`) lacks are drawn (BackupFont), or nullptr. Its
    // fonts' IDs are hashed; their sizes follow from them and are not. The caller's, and must outlive the build, as
    // `fontFamilies` must.
    const BackupFontSet* backupFonts = nullptr;
  };

  // Progress of an incremental (sliceable) section build. Setup/Parse/Finalize are the
  // three temporal phases of createSectionFile; More means the current phase yielded
  // mid-way after spending its time budget and should be resumed on the next call.
  // Done/Failed are terminal. The callers are described in docs/background-rendering.md.
  enum class BuildStep : uint8_t { Setup, Parse, Finalize, More, Done, Failed };

  // Ctor/dtor defined in Section.cpp: both need the complete BuildState type (the
  // unique_ptr member's deleter is instantiated in each), and the dtor must abort a still
  // in-flight incremental build so its partially written cache file doesn't survive.
  explicit Section(const std::shared_ptr<Epub>& epub, int spineIndex, GfxRenderer& renderer);
  ~Section();
  bool loadSectionFile(const BuildParams& p);
  // Removes the file too: for one that is of no use. A chapter that is only to be built again is left on the card, see
  // createSectionFile().
  bool clearCache();
  // What clearCache() does short of removing the file: the section is as one never loaded.
  void dropLayout();
  // After a build whose result the caller does not want to keep: removes its file, unless it took the place of one that
  // was there. The better of the two stays then.
  void discardBuild();
  // For a build of a chapter whose file is being read: what it does to that file waits until takePlace().
  void holdBeside() { holdBeside_ = true; }
  const Held& held() const { return held_; }
  // Does what `held` leaves to be done. The chapter's file must not be open. False when the card does not move the new
  // one, or did not let the one there be read (Held::stays): that one stays.
  static bool takePlace(const Epub& epub, const Held& held);
  // Around a build of this loaded chapter while its pages are being read. begin marks a chapter cut for want of memory
  // as tried (noteCutTry()); false when it has no such mark to take, or the card does not take it, and the build is not
  // to begin. The mark stands once the try has come to nothing (endTry()), and after a crash. A try given up, or one
  // whose result only waits (takeBackTry(), and the destructor), leaves the chapter to be tried again: with the power
  // gone before the new file has its place, a chapter marked as tried would stay cut for good. A chapter that is whole
  // and lacks only style, pictures or tables has no mark: it is tried again whenever the book is opened, as ever.
  bool beginTry();
  void endTry() { tryMarked_ = false; }
  void takeBackTry();
  // Before the loaded file, a chapter cut for want of memory, is built again: marks it as tried (isCutForHeap() is
  // false for it from then on). A chapter the heap can never hold opens at once the next time, also after a build that
  // crashed. False when the card does not take the mark, or for a file laid out without the book's style, whose rebuild
  // has a mark of its own (noteStyleTry()).
  bool noteCutTry();
  // Before the loaded file, laid out without the book's style (isEmbeddedStyleFallback()), is built again with it:
  // marks it as one whose style did not fit (isCssLowHeapDegraded()). The build with style has a file of its own, which
  // is the one loaded from then on; without it, also after a crash, the style is not tried at every entry.
  void noteStyleTry();
  // A page of the loaded file does not load, however often it is asked for: marks the file as one that lacks something,
  // so that it is built again once a session, and any build that lacks nothing takes its place.
  void noteUnreadablePage();
  // Lays the chapter out and keeps it on the card.
  //
  // A build never costs the reader pages there were. While there is a file under the name it is to have, it is written
  // beside it, and takes its place only when it is done and lacks nothing that one has (keepBuild()). So a build that
  // fails, is given up or loses its power leaves the chapter as it was, and one that comes out worse answers false as
  // one that failed does: the caller loads what there is. A build that has to go without the book's style is not begun
  // where the chapter is there whole with it, or is there without it and lacks nothing else. Of one cut short with the
  // style and one without it, the longer stays.
  bool createSectionFile(const BuildParams& p, const std::function<void(int)>& progressFn, bool skipEviction);

  // Incremental section-cache build. Advances the build by at most ~budgetMs of work
  // (budgetMs == 0 means no budget: run to a terminal state in one call) and returns More
  // when work remains. The caller invokes it repeatedly (typically from idle time) until
  // Done or Failed; the build state is owned by this Section across calls. Yield
  // granularity is one ~1 KB inflate-feed chunk, so a slice never interrupts a page's SD
  // write and overshoots the budget by at most one chunk's layout work.
  //
  // Re-entry contract: a later call whose params hash differs from the original request
  // discards the partial build (the partial cache is for the wrong variant) and starts
  // fresh. progressFn/skipEviction only apply when a fresh build is started.
  BuildStep stepSectionBuild(const BuildParams& params, uint32_t budgetMs,
                             const std::function<void(int)>& progressFn = {}, bool skipEviction = false);
  // True while an incremental build is in flight (stepSectionBuild returned More).
  bool hasActiveBuild() const { return static_cast<bool>(buildState_); }
  // Pages known to carry no picture, for the reader's image lane (EpubReaderActivity::stepImageWarmLocked). It looks
  // ahead of the page on screen at every turn, and on a book without pictures six of a turn's eight page loads were
  // only to find none (X3, 2026-11-13: 2.8 ms of card reads a load). The last few are kept, and forgotten whenever the
  // section's pages are: clearCache(), loadSectionFile(), a new build.
  void notePageWithoutPictures(int page);
  bool pageKnownWithoutPictures(int page) const;
  // Optional external scratch region for the build's arena (arena builds only;
  // ignored otherwise): typically the borrowed secondary framebuffer, so build
  // scratch never touches — or fragments — the heap. The region must stay valid
  // until the build completes or is aborted; it is reset (not freed) per build.
  // Call before the first stepSectionBuild/createSectionFile of a build; a null
  // pointer reverts to the internal heap-backed arena.
  // Not a plain setter: if a build is already live on the small owned arena when a large
  // external region arrives, it restarts the build so the region is actually used. See the
  // definition in Section.cpp.
  void setExternalBuildScratch(BuildArena* scratch);
  // This section is one page of the chapter, laid out from `preview` on (PagePreview.h), for a look at a layout: its
  // build stops once the page after it has begun, and says where that is (PagePreview::end); page 0 is the page. It
  // goes into a scratch file of its own, removed with the section, and counts for nothing: no page count is recorded
  // and no cached layout makes way for it. Set before the build; `preview` must outlive the section.
  void setPagePreview(PagePreview* preview) { preview_ = preview; }
  // A build given no external scratch takes a region of this many bytes from the heap and uses it as it would a lent
  // one (the parser state, the CSS rules, the inflate ring and the word cache in it); 0, the default, keeps the 10 KB
  // parse arena. For the boards with PSRAM, where the heap puts the block (HalCapabilities::keepsSecondaryBuffer()):
  // the X4 Pro builds the chapter it opens without lending its secondary buffer, and on the 10 KB arena laid out 75
  // ms a page, against 32 ms a page in the lent PSRAM arena on the same chapter run (2026-11-15). Falls back to the
  // 10 KB arena when the heap has no such block.
  static void setOwnedBuildRegionBytes(size_t bytes);
  // The live build's arena (nullptr when no build is live): read by the per-page heap trace, and by the tests.
  const BuildArena* activeBuildArena() const;
  // Percent of the spine XHTML consumed by the in-flight build (0–100; 100 once the
  // stream is exhausted and only Finalize remains). 0 when no build is live. Feeds the
  // DEBUG_BACKGROUND_WORK overlay.
  int activeBuildPercent() const;
  // Discard an in-flight incremental build: deletes the partially written cache file
  // (its header was never patched, so it must not be left for loadSectionFile to find)
  // and drops the live parser/inflate state. No-op when no build is live. Call on
  // non-consecutive navigation or when render params change.
  void abortSectionBuild();
  // True when current heap headroom permits an embedded-CSS build (the gate startBuild
  // applies before silently downgrading to no-CSS). Exposed so a background caller can
  // refuse to start instead — a downgraded background build would produce the fallback
  // variant and the foreground would still rebuild with CSS, wasting the work.
  // cssRuleCount sizes the dominant contiguous allocation (the selector index,
  // ~16 B/rule) — pass CssParser::ruleCount(), or 0 when unknown. Never logs; callers
  // log refusals at whatever cadence suits them.
  // arenaBacked: the build will bump-allocate the ruleset from a build arena (the borrowed
  // secondary framebuffer) instead of the heap, in which case no heap floor applies. Reader-side
  // callers gate heap-RESIDENT builds and keep the default.
  static bool heapAllowsEmbeddedStyle(size_t cssRuleCount, bool arenaBacked = false);
  std::unique_ptr<Page> loadPageFromSectionFile();
  // Number of pages fully written to the section file during an active build.
  // Increases monotonically as the build progresses; 0 when no build is live.
  // Pages [0, activeBuildPageCount()) are safe to read via loadPageFromActiveBuild().
  uint16_t activeBuildPageCount() const;
  // Where a navigation target lands in the build in progress, once known: a TOC entry of this
  // spine without a fragment is page 0 immediately; one with a fragment, or a bare anchor, is
  // answered as soon as the parser has recorded it (ChapterHtmlSlimParser::
  // lookupAnchorInActiveBuild) and its page is sure to come. nullopt while unknown or when no build
  // is live. The answer is the same one the finished cache gives (tocBoundaries / the anchor map are
  // built from the same records), so the reader can turn the target into a page target and draw it
  // mid-build.
  std::optional<uint16_t> activeBuildPageForTocIndex(int tocIndex) const;
  std::optional<uint16_t> activeBuildPageForAnchor(const std::string& anchor) const;
  // The page a visible-text offset falls on, as getPageForVisibleTextOffset() will answer it, once
  // the build has laid out a page past it. nullopt until then.
  std::optional<uint16_t> activeBuildPageForVisibleOffset(uint32_t offset) const;
  // Where a page the build has laid out starts, as getVisibleTextOffsetForPage() will answer it. nullopt before that.
  std::optional<uint32_t> activeBuildVisibleOffsetForPage(uint16_t page) const;
  // Best-known total page count: the exact pageCount when no build is live (finalized) or once
  // the stream is consumed, otherwise a byte-based projection (pages so far scaled by the
  // consumed fraction) so a "page X of ~Y" display doesn't read off the small build watermark.
  // While text is to come it is above the number of pages built. Adapted from crosspoint-reader PR
  // #2452 by GitHub user itsthisjustin.
  uint16_t estimatedTotalPages() const;
  // Load any page that has already been written during an active build, using the
  // in-memory LUT that grows with every onPageComplete(). Opens a temporary read handle
  // on the same file the build is writing to, syncing the writer first so the read handle
  // sees the latest committed pages (the writer is not synced per page). Must be called
  // between build slices, never concurrently with a slice on another task. Returns nullptr
  // on error. pageIndex must be < activeBuildPageCount().
  // `scratch`: see Page::deserialize -- the mid-build draw passes the build's lent region.
  std::unique_ptr<Page> loadPageFromActiveBuild(uint16_t pageIndex, BuildArena* scratch = nullptr);
  // Pre-decode every image in the section into its .pxc cache. Skips images that are
  // already cached or would show as a placeholder. The decode writes pixels into the
  // framebuffer as a side effect; call renderer.clearScreen() afterward. forceLoad
  // mirrors the effectiveForceLoad rule used at render time. alsoWarmGrayscale
  // additionally decodes the 4-level Bayer variant the AA grayscale planes replay;
  // see Page::warmImageCaches.
  //
  // NOT part of the normal open path: a section only needs image DIMENSIONS to lay out,
  // and those come from the ZIP entry header. Decoding a whole section up front cost 72 s
  // before the first page on an image-heavy book (X4), for pages the reader may never turn
  // to; the per-page warm in renderContents does the same work with the same policy, on
  // demand, borrowing the framebuffer as its arena. The one remaining caller is the
  // pre-reboot heap-recovery pass, which deliberately warms everything so the next boot can
  // render images with no decoder at all.
  // redecodeCoarse: see Page::warmImageCaches -- only for passes with memory to spare, as this one
  // with the framebuffers released, where the full progressive workspace fits.
  void warmAllImageCaches(int xOffset, int yOffset, bool forceLoad, bool monochromeOutput = true,
                          bool alsoWarmGrayscale = false, bool redecodeCoarse = false);
  bool isTruncatedCache() const { return truncatedCache; }
  // What ended the pages before the chapter's text.
  enum class Cut : uint8_t {
    None,
    Memory,     // the heap ran out, the text could not be read on, or anything else but the two below; also built
                // again to no avail, where isCutForHeap() is false
    PageLimit,  // it has more pages than a section may (Page::MAX_PAGES_PER_SECTION)
    Markup,     // an error in the book, which every build and every setting ends at
  };
  Cut cut() const;
  // The text goes on after the last page: that one is no end of the chapter, nor of the book. Not said of an error in
  // the book: how much is behind it nobody can tell, often nothing, and there is no way to more.
  bool endsBeforeItsText() const;
  // True when the last build, or the loaded cache's, left the chapter truncated and another can get further: the heap
  // ran out, the text could not be read to the end (a card error), or an arena build could not go on where one on the
  // heap can (ChapterHtmlSlimParser::anotherBuildCanGoOn()); and no rebuild of that file was tried. A chapter cut by
  // its own markup, or by the page limit, is not one of these.
  bool isCutForHeap() const { return cutForHeap_; }
  // True when the last build ended without a file because the card did not take what it wrote: a full card, or a
  // failing one. pageCount is 0 then, as for a chapter with nothing in it, and this is what tells the two apart.
  bool cardRefused() const { return cardRefused_; }
  // True when the last build ended without a file because the chapter's own gives none: empty, or its markup breaks
  // before the first text. Every build ends like that, so it is read as an empty chapter is. False for a build that
  // lacked memory, and for one that could not read the chapter.
  bool hasNoText() const { return hasNoText_; }
  // Of such a chapter: its file is not empty, so what the error hides may be text.
  bool breaksBeforeItsText() const { return breaksBeforeItsText_; }
  // The chapter was laid out without the book's style, which is asked for. Two ways lead to such a file: the reader had
  // the style switched off, or a build with it was tried and there was no memory for it. Of the second one
  // isCssLowHeapDegraded() is true as well.
  bool isEmbeddedStyleFallback() const { return embeddedStyleFallback; }
  // True when the last build's CSS resolution hit low-heap skips (styles silently
  // missing from the cached pages), or when the loaded cache was written by such a build.
  // Also when the heap refused the build the book's stylesheet table, which left it unscoped, or the style as a whole.
  bool isCssLowHeapDegraded() const { return cssLowHeapDegraded_; }
  // True when this section's layout takes in the heading file before it at the top of its first page (HeadingCarry):
  // the answer its load or build took. The reader reads it (a star on that file is this first page's) rather than ask
  // again from the render task, where the question may inflate the file on the heap.
  bool carriesHeadingFile() const { return carriesHeading_; }
  // True when the last build demoted a table row to paragraphs, or the loaded cache was written
  // by such a build. The reader rebuilds such a chapter once per session when it is entered.
  bool isTableRowDegraded() const { return tableRowDegraded_; }
  // True when the last build laid a shaped-script run out unshaped, or the loaded cache was written by such a build.
  // Rebuilt once per spine per session on entry, as for the table-row flag. Of a loaded cache also true when its build
  // left note texts out (isFootnotePreviewsUnresolved): the two share a bit.
  bool isShapingDegraded() const { return shapingDegraded_; }
  // What the last build counted of its running text with BuildParams::measureBodySize, and the body size that decides
  // (BodySize::sampleOf); nothing (0 characters) for a build that did not count, or did not complete its parse.
  const BodySize::Sample& bodySizeSample() const { return bodySizeSample_; }
  // True when the build (or the loaded cache's build) exceeded a fixed-capacity limit and shows
  // less than the book: see ChapterHtmlSlimParser::CapOverflow.
  bool isSimplified() const { return simplified_; }
  // True when the section is set vertical-rl: the live build's parser while one runs (it decides at <body>), else what
  // the loaded cache or the last build says.
  bool isVertical() const;
  // How the section runs and turns: its request, isVertical() and the book's page progression.
  FlowContext flowContext() const;
  // True when the last build's inline-footnote resolve pass failed, so some of this spine's
  // notes are missing from the store while the cache claims previews are on. Only meaningful
  // right after a build.
  bool isFootnotePreviewsUnresolved() const { return footnotePreviewsUnresolved_; }
  // True when the last build dropped an image (to alt text, or altogether) on a heap refusal —
  // transient, unlike an unreadable image. Set right after a build, and also by loadSectionFile() from the cached
  // header, so a cold open can rebuild what a starved build left out.
  bool isImageHeaderDegraded() const { return imageHeaderDegraded_; }
  // True while an incremental build is in flight and its CSS resolver has ALREADY hit a
  // low-heap skip, or it goes without the book's style altogether — i.e. the in-progress result
  // is going to be css-degraded. Lets a sliced caller (Background-B) abort early instead of
  // finishing a build it will discard. False when no build is live or no skips have occurred yet.
  bool activeBuildCssDegraded() const;
  // The second of the two alone: the style was asked for and there was no memory for it. Known before the build has a
  // page, so one that is not kept for it need not show any.
  bool activeBuildLeavesStyleOut() const;

  // Given a page in this section, return the TOC index for that page. While the section is being laid out, for a page
  // it has: by the anchors recorded so far.
  int getTocIndexForPage(int page) const;
  // Given a TOC index, return the start page in this section.
  // Returns nullopt if the TOC index doesn't map to a boundary in this spine (e.g. belongs to a different spine).
  std::optional<int> getPageForTocIndex(int tocIndex) const;
  // The same for a jump to it, with a read of the card where the boundaries do not have it: there was no heap for them,
  // or the file does not have the entry's place (nullopt). Of a finished section.
  std::optional<int> findPageForTocIndex(int tocIndex) const;
  // The TOC entry Previous Section goes to from `tocIndex`, an entry of this spine: the last one that starts on an
  // earlier page than it does, else the entry before the spine's first, negative when the TOC has none. Entries can
  // share a page (rows of one table, which take no page break), where the entry before `tocIndex` may be on its page
  // and the step would show the same page again. While the section is being laid out, from the entry of a page it has.
  int tocIndexBefore(int tocIndex) const;
  // The TOC entry Next Section goes to from `tocIndex`, the entry getTocIndexForPage gave: the first one that starts on
  // a later page of this file, else the one after the file's last. The TOC's size when there is none. While the section
  // is being laid out, the next one the build has not come to counts as later.
  int tocIndexAfter(int tocIndex) const;
  // The same two by the TOC alone, for a file that is not loaded or whose build has not come to `tocIndex`.
  static int tocIndexBefore(const Epub& epub, int tocIndex);
  static int tocIndexAfter(const Epub& epub, int tocIndex);

  struct TocPageRange {
    int startPage;  // inclusive
    int endPage;    // exclusive
  };
  // Returns the page range [start, end) within this spine that belongs to the given TOC index.
  std::optional<TocPageRange> getPageRangeForTocIndex(int tocIndex) const;

 private:
  // getTocIndexForPage() while the build runs.
  int activeBuildTocIndexForPage(int page) const;

 public:
  // Look up the page number for an anchor id from the section cache file.
  std::optional<uint16_t> getPageForAnchor(const std::string& anchor) const;
  // Returns the printed-page label for a rendered page, wrapped in parens (e.g. "(42)"), if
  // one or more EPUB pagebreak markers / NCX <pageList> / page-map entries land on it.
  // Returns nullopt when no printed-page anchor falls on this exact page.
  std::optional<std::string> getPrintedPageLabelForPage(uint16_t page) const;
  // Like getPrintedPageLabelForPage but returns the most recent printed-page label at or
  // before `page` (raw label, no parens). Useful for pre-filling jump-to-page dialogs when
  // the current rendered page doesn't itself carry an anchor. Returns nullopt when no
  // printed-page anchor exists on this or any earlier page in the section.
  std::optional<std::string> getNearestPrintedPageLabelAtOrBefore(uint16_t page) const;

  // Standalone lookup that doesn't require a loaded Section. Walks the spine's cache bucket
  // (Epub::spineCacheDir), finds any cache variant for `spineIndex`, reads its printed-page label map,
  // and returns the parenthesised label for `page` if one is recorded. Returns nullopt when
  // no cache exists or the page carries no printed-page anchor. Used by SleepActivity to
  // augment the overlay without instantiating a full Section + render parameters.
  static std::optional<std::string> getPrintedPageLabelFromCache(const std::string& bookCachePath, int spineIndex,
                                                                 uint16_t page);

  // Look up the page number for a paragraph index (1-based, from XPath p[N]).
  // Uses the per-page paragraph LUT stored in the section cache.
  // Returns nullopt if the paragraph LUT is not available (old cache format), pIndex is 0,
  // which is not a paragraph but the LUT's "no <p> seen yet" value, or the chapter counts none
  // (its paragraphs are wrapped). Past the last one: the last page.
  std::optional<uint16_t> getPageForParagraphIndex(uint16_t pIndex) const;

  // Look up the page number for a running <li> index (1-based, the Nth <li> at any depth
  // in the chapter). Used to snap KOReader-supplied list-item XPaths to a precise page
  // the same way getPageForParagraphIndex handles <p>-anchored XPaths.
  // Returns nullopt as above, for a chapter without list items too.
  std::optional<uint16_t> getPageForListItemIndex(uint16_t liIndex) const;

  // Look up the paragraph index for a given page number.
  // Returns the 1-based paragraph index of the last <p> element on or before the page.
  // Returns nullopt if the paragraph LUT is not available (old cache format) or the page has no
  // such <p> at all -- which is every page of a chapter whose paragraphs are not direct children
  // of <body> (`<body><div><p>`, what Calibre emits), since only body-child <p>s are counted.
  // Callers must treat that as "this page cannot be anchored on a paragraph" and fall back to
  // the page number; it is NOT an anchor on paragraph 0.
  std::optional<uint16_t> getParagraphIndexForPage(uint16_t page) const;
  // The number of visible bytes of the chapter's source text before the page's first element
  // (VisibleText.h's rule, counted by the layout parser). What a KOReader sync pushes for the
  // page. nullopt if the LUT is unavailable or the page is beyond it (a truncated build).
  std::optional<uint32_t> getVisibleTextOffsetForPage(uint16_t page) const;
  // The end of the page's window of visible text: the first start of a LATER page that is strictly
  // greater than this page's start. Page starts can tie (an empty or image-only page is back-filled
  // with the next element's offset), so "the next page's start" would give an empty window.
  // nullopt if the page has no start or no later page starts beyond it (the last window, which
  // callers read as UINT32_MAX).
  std::optional<uint32_t> getVisibleTextOffsetAfterPage(uint16_t page) const;
  // The page a visible-text offset falls on: the last page whose start is <= offset, so a run of
  // pages sharing one start (an image or rule page before the text at that offset) answers its
  // last page, the text page; an offset below page 0's start (a chapter that opens with hidden
  // text) answers page 0. How a pulled KOReader position becomes a page. nullopt if the LUT is
  // unavailable or empty.
  std::optional<uint16_t> getPageForVisibleTextOffset(uint32_t offset) const;

 private:
  // Allocates buildState_ and runs Setup. Applies the low-heap embedded-CSS downgrade.
  // requestedHash is the property hash of the params as requested by the caller (before
  // any CSS downgrade) — used to detect stale partial builds on later calls.
  // Returns false (with buildState_ cleared) on failure.
  bool startBuild(const BuildParams& params, const std::function<void(int)>& progressFn, uint32_t requestedHash);
};
