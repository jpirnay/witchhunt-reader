#pragma once

#include <ChunkedVector.h>
#include <HalStorage.h>

#include <list>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "CssStyle.h"

namespace serialization {
class BufferedFileReader;
class BufferedFileWriter;
}  // namespace serialization

class BuildArena;  // lib/Memory — optional backing store for the disk index (Phase 2)

#ifdef CSS_SHEET_TABLE_FAULT_INJECTION
// Host tests only (firmware never defines it): the stylesheet table refused its heap block, as a fragmented heap would.
// Inert until a test sets a field.
struct CssSheetTableFaults {
  int refuseLoads = 0;         // loads of the table refused (CssParser::loadSheetTable), counted down; -1: every one
  bool refuseCompile = false;  // the compile's growth of the staged table refused (beginSheetRange, noteImport)
};
inline CssSheetTableFaults& cssSheetTableFaults() {
  static CssSheetTableFaults faults;
  return faults;
}
#endif

/**
 * Lightweight CSS parser for EPUB stylesheets
 *
 * Parses CSS files and extracts styling information relevant for e-ink display.
 * Uses a two-phase approach: first tokenizes the CSS content, then builds
 * a rule database that can be queried during HTML parsing.
 *
 * Supported selectors:
 *   - Element selectors: p, div, h1, etc.
 *   - Class selectors: .classname
 *   - Combined: element.classname
 *   - Compounds: .a.b, p.a.b, #id.a, p#id.a (up to 7 classes), and the universal *
 *   - Descendant and child combinators between compounds: blockquote p, div.poem > p
 *   - Grouped: selector1, selector2 { }
 *
 * Not supported (silently ignored):
 *   - Sibling combinators (+, ~) and attribute selectors
 *   - Pseudo-classes and pseudo-elements, but ::first-letter (and :first-letter) after a selector the rules above
 *     take, kept apart for the paragraph's drop cap (resolveFirstLetterStyle)
 *   - Media queries (content is skipped)
 *   - @import and the other at-rules; an @supports block is skipped too, unless all it tests is initial-letter
 *     (supportsInitialLetter): its rules are read as if it were not there. An @import is not followed (every
 *     stylesheet of the book is compiled anyway), but the sheet it names is recorded (sheetImports), so that a chapter
 *     that links the importing sheet resolves against it too (scopeToSheets)
 *
 * @font-face rules are not styles: they are collected into a side file next to the rule cache
 * (fontFaces / loadFontFaces), for the book's embedded fonts.
 */
class CssParser {
 public:
  struct ResolveStats {
    uint32_t resolveCalls = 0;
    // Resolves that may have gone without rules the book has: skipped below the heap floor, or its rules cache did not
    // load, for memory or for the card, or the card did not give a rule of it (counted once a rule and load). Never
    // counted for a book without a rules cache, or whose cache holds no rule.
    uint32_t lowHeapSkips = 0;
    uint32_t lowHeapRescuedHits = 0;
    uint32_t lowHeapDiskBypasses = 0;
    uint32_t mapHits = 0;
    uint32_t hotHits = 0;
    uint32_t diskHits = 0;
    uint32_t misses = 0;
    uint32_t negativeHits = 0;
  };

  // True when every loaded rule (index + style pool) is resident in arena memory, so every
  // lookupRules() is served without touching SD. Callers use this to tell a REAL low-heap
  // degradation from a harmless one: under heap pressure resolveStyle() still counts a
  // lowHeapSkip and passes allowDiskLookup=false, but the resident branch in lookupRules()
  // returns before that flag is ever read — the styles come back complete either way.
  // Treating those skips as degradation discards correct work (measured on X3: a 14-page
  // background build thrown away, forcing the released-path rebuild that then fails its
  // framebuffer realloc).
  bool isArenaResident() const {
    return (own_.resident != nullptr || late_.resident != nullptr) && own_.index == nullptr && late_.index == nullptr;
  }

  // Bump when CSS cache format or rules change; section caches are invalidated when this changes
  // v8: v7 builds wrote saveToCache() payloads without the cssFloat byte the reader
  //     expects — bump invalidates those malformed caches.
  // v9: header gains a 4-byte indexOffset field; a pre-sorted {hash,offset} array is
  //     appended after the rule payloads so ensureCacheIndexLoaded() can bulk-read the
  //     entire index in one seek instead of scanning every selector record individually.
  // v10: indexOffset field removed; the sorted index is placed immediately after the
  //      11-byte header (before rule payloads), so ensureCacheIndexLoaded() reads header
  //      + index sequentially from file position 0 — no seek over the 37KB rule block.
  // v11: style payload gains a trailing smallCaps byte (font-variant: small-caps).
  // v12: ID selectors (#id, tag#id) are now stored and resolved.
  // v13: style payload gains fontSizeMultiplier (float + defined byte). Before this,
  //      font-size from stylesheets was parsed but silently DROPPED on device because
  //      every rule round-trips through this cache (only inline style="" survived).
  // v14: style payload gains a block-flags byte persisting listStyleNone and
  //      pageBreakBefore/After — the same dropped-through-the-cache defect as v13, so
  //      stylesheet-driven list markers and page breaks now actually reach the parser.
  // v15: rules with no renderer-supported declarations are omitted from the cache.
  // v16: img width/height record an explicit `auto` (and honour !important), so a later
  //      `height: auto` in the cascade clears an earlier length instead of being dropped.
  // v17: a flags byte after the header counters, carrying hasIdSelectors. Without it the
  //      "does any rule match on #id" question can only be answered while PARSING the CSS, and
  //      the normal path loads a compiled cache instead — so every id-bearing element paid two
  //      guaranteed-miss rule lookups on every book.
  // v18: `!important` is stripped from every declaration value, not only the dozen properties
  //      that remembered to do it, so margins, text-align, text-indent and the font/text
  //      shorthands no longer drop a declaration that carries the marker.
  // v19: `color`/`-webkit-text-fill-color: transparent` (and alpha-zero colours), `opacity: 0`
  //      and `visibility: hidden` are parsed and persisted (one visibility-flags byte). A cache
  //      compiled by v18 never saw `color`, so it is stale for exactly the books this is for --
  //      the PDF-to-EPUB conversions whose OCR layer is transparent text under a scan.
  // v20: `background-image` (and the url in a `background` shorthand) is recorded in a side file
  //      next to the rule cache (see backgroundImageFor). A v19 compile never looked for it, so
  //      a book whose picture is a CSS background (Alice's rabbit hole) kept showing none.
  // v21: `display` keeps Inline apart from Block (#388). A v20 cache stored display:inline as
  //      Block, which would now lay those spans out as blocks.
  // v22: every rule record carries its source order (u16 after the selector), and a selector
  //      declared again further down is kept as a second record instead of merged into the first:
  //      rules now apply by specificity, then stylesheet order (see resolveStyle).
  // v23: compound selectors (.a.b, p#id.a, *): the header gains the byte count of the complex-rule
  //      table, which follows it, before the sorted index (see complexTable).
  // v24: page-break-before/after (and break-*) `auto`, `avoid` and `avoid-page` are kept as an explicit
  //      "no break", so a more specific or later rule cancels an `always`; v23 dropped them.
  // v25: descendant and child selectors: a complex rule is a chain of compounds (see complexTable).
  // v26: `inherit` for font-weight, font-style and text-align is kept as an explicit marker that
  //      beats lower rules and then leaves the element to its parent; v25 stored it as normal/left.
  // v27: font-size records whether it is relative to the parent (em, %) or to the body (rem, px, pt,
  //      keywords), so nested rem and px sizes stop compounding; v26 kept only the multiplier.
  // v28: `font-family` is parsed and persisted (its first family, hashed; see fontFamilyHash), and
  //      @font-face rules are recorded in a side file (see loadFontFaces). A v27 compile never
  //      looked at either, so a book's embedded fonts would stay unknown.
  // v29: `font-family` also keeps the list's generic serif or sans-serif (CssFontFamily), which v28
  //      dropped.
  // v30: `line-height` is persisted, as a multiple of the font size; v29 dropped it from the cache and
  //      stored it relative to a 1.5 base.
  // v31: `text-emphasis-style` (and `text-emphasis`, with the -epub- and -webkit- prefixes) is persisted: a mark
  //      in bits 3-6 of the smallCaps byte, defined in bit 2; in the resident pool, extra bit 5 and a mark byte.
  // v32: what an <hr> leaves to draw (CssStyle::ruleBorder), from the border and background properties: bits 6-7 of the
  //      visibility flags byte; in the resident pool, bits 6-7 of the extra byte.
  // v33: class and id names in selectors keep their case (only element names fold). A v32 cache stores them
  //      lowercased, so a mixed-case class would no longer match its own rule.
  // v34: the font-size keywords take the CSS Fonts 4 scale (small 8/9, x-large 3/2, xx-large 2, xxx-large 3, smaller
  //      1/1.2); a v33 cache stores small and smaller as 0.8, x-large as 1.4 and xx-large as 1.6.
  // v35: `white-space` is persisted, in bits 12-14 of the flow word (packFlow); a v34 cache never recorded it.
  // v35 also: `initial-letter` (a byte after the flow word) and ::first-letter rules (flags bit 2) are persisted.
  // v35 also: borders and background colours (CssBox, three bytes after the initial-letter byte; the <hr> facts too).
  // v35 also: vertical-align middle, text-top, text-bottom, top, bottom and a length (three vertAlign bytes).
  // v36: the file ends with the sheet table (each stylesheet's range of rule orders and the sheets its @import rules
  //      name; see sheetRanges), and a selector redeclared at the start of a sheet no longer merges into the rule that
  //      ended the sheet before it. Otherwise the rule records and the index are as v35 wrote them.
  // v37: a length is 16.16 fixed point (CssLength), the font-size multiplier and the line-height TextScale (u32);
  //      floats before. The payload's size is unchanged.
  // v38: vw, vh, vmin and vmax (and their s/l/d forms) keep their unit, CssUnit 6-9; a v37 cache holds them as pixels.
  // v39: `text-transform` is persisted, in bits 4-6 of the font-size flags byte; a v38 cache never recorded it.
  // v40: list-style-type is persisted, not only `none` of it: its upper two bits in bits 6-7 of the block flags byte.
  // v41: a font-weight of 501 to 699 is stored as bold; a v40 cache holds it as normal.
  // v42: `float: none` is kept as declared (bit 2 of the cssFloat byte), so it takes a lower rule's float off; a v41
  //      cache holds it as not declared.
  // v42 also: `line-height: normal` is kept as declared, with a multiple of 0; a v41 cache holds it as not declared.
  // v42 also: text-orientation, which nothing read, is no longer kept: bits 7-8 of the flow word are 0.
  // v43: a stylesheet over 128 KB is in the rules, with a range of KEPT_ORDERS orders; a v42 cache was saved without
  // it. Its rules are the last records, and have a run of the index of their own (lateRuleCount_).
  static constexpr uint8_t CSS_CACHE_VERSION = 43;
  // Bytes before the complex-rule table and the sorted offset index: version(1) + ruleCount(2) +
  // totalSelectorCandidates(4) + unsupportedSelectorSkips(4) + flags(1) + complexTableBytes(2) + lateRuleCount(2) +
  // lateSheets(8) + lateRecords(4).
  static constexpr uint32_t CSS_CACHE_HEADER_BYTES = 28;

  // Retained RAM per rule in disk-backed lookup mode (the sorted SelectorEntry index).
  // Heap gates (Section::heapAllowsEmbeddedStyle) size their contiguous-block floor
  // from this; a static_assert in CssParser.cpp pins it to sizeof(SelectorEntry).
  static constexpr size_t CSS_INDEX_BYTES_PER_RULE = 8;

  explicit CssParser(std::string cachePath) : cachePath(std::move(cachePath)) {}
  ~CssParser() = default;

  // Non-copyable
  CssParser(const CssParser&) = delete;
  CssParser& operator=(const CssParser&) = delete;

  /**
   * Load and parse CSS from a file stream.
   * Can be called multiple times to accumulate rules from multiple stylesheets.
   * @param source Open file handle to read from
   * @return true if parsing completed (even if no rules found)
   */
  bool loadFromStream(FsFile& source);

  /**
   * Look up the style for an HTML element, considering tag name, class, and id attributes.
   * Applies the CSS cascade: every matching rule, ordered by specificity (ids, then classes, then
   * the element name) and, between rules of equal specificity, by stylesheet order -- the later
   * rule wins. The order of the classes in the class attribute plays no part.
   *
   * @param tagName The HTML element name (e.g., "p", "div")
   * @param classAttr The class attribute value (may contain multiple space-separated classes)
   * @param idAttr The id attribute value (empty string if absent)
   * @return Combined style with all applicable rules merged
   */
  // True when at least one selector in the sheet matches on an element id (#id or tag#id). When
  // it is false an element's id cannot affect its style, so callers may ignore the id entirely --
  // which lets them share one cached style across every element with the same tag and class
  // instead of one per id. Persisted in the rule cache; see CSS_CACHE_VERSION v17.
  [[nodiscard]] bool hasIdSelectors() const { return hasIdSelectors_; }
  // True when the book's stylesheets had more rules than MAX_RULES: the cache holds the first
  // MAX_RULES and the rest are missing. Persisted in the cache flags byte (bit 1), so the book is
  // parsed once and says so on every open, instead of re-parsing on every open and hitting the
  // cap again (memory audit 2026-09, R4).
  [[nodiscard]] bool rulesTruncated() const { return rulesTruncated_; }
  // Selector census of the parsed (or loaded) sheets: selectors seen in rules with a supported
  // declaration, and how many of those the resolver could not use. Diagnostics and host tests.
  [[nodiscard]] uint32_t selectorCandidates() const { return totalSelectorCandidates_; }
  [[nodiscard]] uint32_t unsupportedSelectors() const { return unsupportedSelectorSkips_; }
  [[nodiscard]] uint16_t complexTableBytes() const { return complexBytes_; }

  // Descendant and child selectors (`blockquote p`, `div.poem > p`) match an element against its
  // open ancestors. A caller that walks the document keeps, for each open element, which of the
  // sheet's compounds it matches (compoundMask) and passes those of the element's ancestors. No
  // Ancestry (or depth 0): descendant and child rules do not match, everything else does.
  struct Ancestry {
    const uint64_t* masks = nullptr;  // outermost first; masks[depth - 1] is the parent
    size_t depth = 0;
    uint64_t self = 0;  // the element's own compoundMask
  };
  // True when the sheet has compound, descendant or child selectors, so compoundMask is worth
  // calling; false for most books, which then pay nothing for any of this.
  [[nodiscard]] bool hasComplexRules() const { return complexBytes_ > 0; }
  // Which of the sheet's compounds the element matches, one bit each; 0 without complex rules.
  [[nodiscard]] uint64_t compoundMask(const std::string& tagName, const std::string& classAttr,
                                      const std::string& idAttr) const;

  // dependsOnAncestors (optional) is set when a descendant or child rule could apply to the element:
  // the style then depends on where the element stands, and must not be reused for another element
  // with the same tag and class.
  [[nodiscard]] CssStyle resolveStyle(const std::string& tagName, const std::string& classAttr,
                                      const std::string& idAttr = {}, const Ancestry* ancestry = nullptr,
                                      bool* dependsOnAncestors = nullptr) const;

  // ::first-letter rules (`p.first::first-letter`, `.chapter:first-letter`, `div.chapter > p.first::first-letter`): a
  // selector the rules of elements take, then the pseudo-element. One of one tag, class, tag.class, id or tag#id is
  // kept under its selector with the pseudo-element, a compound, descendant or child one in the complex-rule table,
  // marked. One with a pseudo-class or a sibling combinator is unsupported, as for an element's rule. True when the
  // sheet has one (persisted, cache flags bit 2).
  [[nodiscard]] bool hasFirstLetterRules() const { return hasFirstLetterRules_; }
  // The style the sheet gives the element's first letter: its ::first-letter rules, by the cascade resolveStyle
  // applies, the descendant and child ones matched against `ancestry` as resolveStyle matches them. Empty when the
  // sheet has none.
  [[nodiscard]] CssStyle resolveFirstLetterStyle(const std::string& tagName, const std::string& classAttr,
                                                 const std::string& idAttr = {},
                                                 const Ancestry* ancestry = nullptr) const;
  // Whether an @supports block's prelude ("supports (initial-letter: 3)") holds for this parser: true when the
  // condition is one or more initial-letter (or -webkit-initial-letter) tests of values it reads, joined by `and` or
  // `or`. Any other condition, `not` included, is taken to fail, so the block is skipped as every @supports block was
  // before.
  [[nodiscard]] static bool supportsInitialLetter(std::string_view prelude);

  /**
   * Parse an inline style attribute string.
   * @param styleValue The value of a style="" attribute
   * @return Parsed style properties
   */
  [[nodiscard]] static CssStyle parseInlineStyle(const std::string& styleValue);

  /**
   * Check if any rules have been loaded
   */
  [[nodiscard]] bool empty() const;

  /**
   * Get count of loaded rule sets
   */
  [[nodiscard]] size_t ruleCount() const;
  // Of these, the ones a chapter's build cannot do without: all but those of a sheet that was read last (LateRules).
  [[nodiscard]] size_t ownRuleCount() const;

  /**
   * Clear all loaded rules
   */
  void clear();

  /**
   * Clear per-section caches (hot/negative LRU) between section builds.
   * Retains the disk index in RAM if it fits within 10 KB, avoiding a cold SD
   * re-read (~240 ms) on the next section. Evicts if larger to protect heap.
   *
   * evictEverything=true is the defragmentation variant: it also drops the
   * retained disk index (lazily re-read from SD on the next resolve) and swaps
   * the unordered containers down so their bucket arrays are returned to the
   * heap — plain clear() keeps buckets allocated, and those small blocks can
   * pin the released-framebuffer hole a secondary-buffer realloc needs back.
   */
  void clearCaches(bool evictEverything = false);

  /**
   * Check if CSS rules cache file exists
   */
  bool hasCache() const;
  // True when the rules cache is of this firmware's CSS_CACHE_VERSION, so a load reads it instead
  // of compiling the stylesheets again: an open and a one-byte read (cache_version::isCurrent).
  // A file of another version counts as no cache wherever the stylesheets are compiled or the CSS
  // is waited for: loadFromCache() deletes it, and the book would be unstyled until the next open.
  bool cacheIsCurrent() const;

  /**
   * Delete CSS rules cache file exists
   */
  void deleteCache() const;

  /**
   * Save parsed CSS rules to a cache file.
   * @return true if cache was written successfully
   */
  bool saveToCache() const;

  /**
   * Load CSS rules from a cache file.
   * Clears any existing rules before loading.
   * @return true if cache was loaded successfully
   */
  // LateRules::WhenNeeded leaves out the rules of the sheets that were read last (SheetPlace): up to MAX_RULES of them
  // in a book whose chapters may link none. Once the chapter's sheets are known, lateRulesNeeded() says whether to ask
  // for them with loadLateRules(). Also where the index has them from the chapter before: it can be read again in the
  // middle of the build, and then reads what was asked for. Without the memory for them the others stay as they are,
  // also in a load of All.
  enum class LateRules : uint8_t { All, WhenNeeded };
  bool loadFromCache(LateRules late = LateRules::All);
  [[nodiscard]] bool lateRulesNeeded() const {
    return cacheIndexLoaded_ && lateRuleCount_ != 0 && (scopedSheets_ == 0 || (scopedSheets_ & lateSheets_) != 0);
  }
  bool loadLateRules();
  // They were asked for, and the index that is loaded has them not: there was no memory for them.
  [[nodiscard]] bool lateRulesMissing() const {
    return lateRulesWanted_ && late_.count < lateRuleCount_ && lateRulesNeeded();
  }
  // What was resolved since resetResolveStats() may lack styles, for want of memory or because the card did not give
  // them: nothing to keep as the book's.
  // Skipped lookups say nothing where the rules are resident in the build's region (isArenaResident()).
  [[nodiscard]] bool missedRules() const {
    return lateRulesMissing() || (resolveStats_.lowHeapSkips != 0 && !isArenaResident());
  }
  // The last load found the rules cache whole and had no memory for its rules: no block on the heap, or no room in the
  // region lent to the build. That is no cache to compile again (Epub::load): the next load may well have the room.
  [[nodiscard]] bool rulesRefused() const { return rulesRefused_; }

  // Low-memory CSS compilation pipeline:
  // - beginCacheCompile(): starts streaming compile mode
  // - appendCompiledFromStream(): parses one stylesheet stream into compile staging
  // - endCacheCompile(): finalizes cache file from staged records
  bool beginCacheCompile();
  bool appendCompiledFromStream(FsFile& source);
  // `scratch`: a lent region the finish may take its two 2 KB windows from (null: the heap).
  bool endCacheCompile(BuildArena* scratch = nullptr);
  // Abort a streaming compile (e.g. a stylesheet was skipped for low heap): discards the staged
  // temp file and persists NOTHING, so hasCache() stays false and the next open re-parses.
  // Persisting a partial compile is poison: an empty/incomplete index loads as VALID on every
  // later open, permanently stripping the book's styles until the cache is manually cleared.
  void abortCacheCompile();
  // A sheet that is read last gives way to the others: without the memory for it, or when the card does not give it,
  // the cache holds what was read of it and says so. The next open with the memory for all compiles once more.
  void cutLateSheet() { lateSheetCut_ = true; }
  [[nodiscard]] bool lateSheetCut() const { return lateSheetCut_; }
  // The loaded cache is one to compile once more. Only once (retryLateSheet(), before the compile): each time lays the
  // book's chapters out again.
  [[nodiscard]] bool lateSheetToRetry() const { return lateSheetCut_ && !lateSheetRetried_; }
  void retryLateSheet() { lateSheetRetried_ = true; }

  // CSS lookup telemetry helpers for tuning memory/caching behavior on-device.
  void resetResolveStats() const;
  [[nodiscard]] ResolveStats getResolveStats() const;
  void logResolveStats(const char* context) const;

  // Resident-arena memory breakdown (valid after a RESIDENT load; zero otherwise). Lets host
  // benchmarks and device logs quantify the CSS footprint and the dedup/compression win.
  struct ResidentFootprint {
    uint16_t ruleCount = 0;       // selectors in the index
    uint16_t distinctStyles = 0;  // pool entries after dedup
    uint32_t indexBytes = 0;      // sorted {hash, styleIdx} index
    uint32_t poolBytes = 0;       // distinct-style pool (compressed once compression lands)
    uint32_t totalBytes() const { return indexBytes + poolBytes; }
  };
  [[nodiscard]] ResidentFootprint getResidentFootprint() const;

  // Arena mode (docs/memory-allocation-strategy.md §4, class C). A section built with the
  // secondary framebuffer BORROWED (not freed) runs with ~52 KB less general heap than a
  // released build, so the resolver would otherwise self-degrade below MIN_FREE_HEAP_FOR_CSS
  // and its result gets discarded. These two knobs relocate the resolver's footprint into
  // the borrowed block instead:
  //   - setIndexArena(): the sorted disk index (SelectorEntry[]) is bump-allocated from the
  //     given arena rather than the heap vector. Pass nullptr to return to the heap vector.
  //     The arena owns the memory (reset per build); the parser only holds a view and drops
  //     it on clear()/clearCaches(), reloading lazily from disk on the next resolve.
  //   - setLeanResolve(true): skip the hot-rule LRU entirely (every lookup is index
  //     binary-search + one disk read) and use the lower LEAN_MIN_FREE_HEAP_FOR_CSS floor.
  //     With the index off-heap and no hot cache growth, the resolver's heap footprint is a
  //     few small strings, so the lower floor stays clear of the fault zone.
  // Both are reset by clear() so the shared per-epub instance never carries them into a
  // later heap-backed build or leaves a dangling arena view.
  void setIndexArena(BuildArena* arena) {
    indexArena_ = arena;
    arenaLoadAttempted_ = false;
  }
  void setLeanResolve(bool enable) { leanResolve_ = enable; }
  bool leanResolve() const { return leanResolve_; }
  // With less free heap than this resolveStyle() reads no rules from the card and counts a skip. Whoever holds memory
  // while styles are resolved leaves it that much.
  [[nodiscard]] size_t resolveHeapFloor() const;

  // Background images. The renderer cannot paint behind text, so an element's background picture
  // reaches the page as a picture of its own, placed after the element's content (see
  // ChapterHtmlSlimParser::noteBackgroundImage). It is not a CssStyle property: a path does not
  // fit the fixed-size style records the rule cache and the arena pool are built on, and almost
  // no book has one. Instead every rule that sets one records {selector, path} while the sheets
  // are compiled, and the list is kept in a small side file next to the rule cache (absent when
  // the book has none).
  //
  // Only a `no-repeat` background is recorded. A repeating one is a texture or a tile -- paper,
  // a border, a gradient strip -- and turned into a picture it would be a page of noise.
  struct BackgroundDeclaration {
    bool declared = false;  // a background / background-image declaration was seen
    std::string url;        // its url(), unresolved; empty for none, a colour, or a data: URI
    bool noRepeat = false;  // background-repeat (or the shorthand) said no-repeat
  };
  // Reads the background declarations of a rule body or a style attribute; the last one wins.
  [[nodiscard]] static BackgroundDeclaration parseBackground(std::string_view declarations);
  // The stylesheet about to be compiled, as a path inside the EPUB: url() resolves against its
  // directory. Set before each appendCompiledFromStream / loadFromStream. It starts the sheet's
  // range of rule orders (sheetRanges), or with `place` goes on in the one that was kept for it.
  struct SheetPlace {
    uint16_t firstOrder = 0;  // the rule orders kept: firstOrder <= order < endOrder
    uint16_t endOrder = 0;
    uint8_t sheet = 0;  // its index in sheetRanges()
  };
  void setStylesheetPath(const std::string& sheetPathInEpub, const SheetPlace* place = nullptr);
  // Keeps the place a stylesheet has among the others, for one that is compiled after them (Epub::parseCssFiles reads a
  // long one last): KEPT_ORDERS rule orders, more than MAX_RULES and the complex rules together take. For
  // MAX_KEPT_PLACES sheets a compile, which leaves the others half of all orders. Such sheets are read in the order
  // they stand in, so of two the first can take all the room there is.
  [[nodiscard]] SheetPlace keepPlaceForStylesheet(const std::string& sheetPathInEpub);
  static constexpr uint16_t KEPT_ORDERS = 4096;
  static constexpr size_t MAX_KEPT_PLACES = 8;
  // The background picture of an element as an EPUB path (directory of its sheet + url, not yet
  // normalised or unescaped), or nullptr. Same cascade as resolveStyle for the selectors it keeps
  // (tag, .class, tag.class, #id, tag#id): the most specific wins, then the later rule.
  [[nodiscard]] const std::string* backgroundImageFor(const std::string& tagName, const std::string& classAttr,
                                                      const std::string& idAttr = {}) const;

  // A book's embedded fonts: one @font-face rule each, in source order, recorded while the sheets
  // are compiled (at most MAX_FONT_FACES) and kept in a side file next to the rule cache, absent
  // when the book declares none. Read back as records (loadFontFaces), one face at a time
  // (nextFontFace): a face's text points into them.
  struct FontFace {
    uint32_t family = 0;    // fontFamilyHash() of the declared name
    uint16_t weight = 400;  // font-weight: 100-900, normal 400, bold 700
    bool italic = false;    // font-style other than normal
    std::string_view name;  // the declared family name as written, unquoted
    // The src url() the reader can best use, joined to its sheet's directory: an EPUB path, not
    // yet normalised or unescaped. TrueType first, then OpenType, then anything else; never
    // WOFF2, SVG, EOT, a data: URI or a remote font.
    std::string_view href;
  };
  static constexpr size_t MAX_FONT_FACES = 32;
  // A family name's identity, as font-family and @font-face compare names: case-insensitive, runs
  // of whitespace as one space, quotes removed. Never 0, which CssStyle::fontFamily keeps for the
  // reader's font, and its low two bits are 0 (CssFontFamily).
  [[nodiscard]] static uint32_t fontFamilyHash(std::string_view name);
  // The face records of the book whose cache is at `cachePath`, for nextFontFace. False when there
  // are none or the side file cannot be read. `stale` (optional) tells a file of another version, which is
  // not "no faces" but "not known until the stylesheets are compiled again", from an absent one.
  static bool loadFontFaces(const std::string& cachePath, std::string& records, bool* stale = nullptr);
  // Takes the first face off `records`. False when none is left (or the rest is damaged).
  static bool nextFontFace(std::string_view& records, FontFace& face);

  // The stylesheet each rule came from (v36), for a chapter to resolve against only the sheets it links
  // (scopeToSheets). A rule's order runs on across the book's sheets in the order they are compiled (nextRuleOrder_),
  // so each sheet owns one contiguous range of orders, which setStylesheetPath starts. The compile records each sheet's
  // range and the sheets its @import rules name in a table at the end of the rules cache, written last, so that a valid
  // table marks a complete file. It is read with the index (ensureCacheIndexLoaded), onto the heap. No rule changes for
  // it.
  struct SheetRange {
    uint32_t pathHash = 0;    // sheetPathHash of the sheet's path in the EPUB; kFoldedSheets for the fold (below)
    uint16_t firstOrder = 0;  // its rules' orders: firstOrder <= order < endOrder, empty for a sheet without rules
    uint16_t endOrder = 0;
  };
  struct SheetImport {
    uint32_t importedHash = 0;  // sheetPathHash of the path an @import names, resolved against its sheet's folder
    uint8_t importer = 0;       // the importing sheet's index in sheetRanges()
  };
  // A book with more sheets keeps MAX_SHEETS ranges: the last takes in its 64th sheet and every one after it, and its
  // path hash becomes kFoldedSheets, a range for every chapter. Past MAX_SHEET_IMPORTS imports, when the orders run
  // out (nextRuleOrder_ saturates) or when the heap has no block for the table, the compile records an empty table:
  // every rule applies to every chapter, as before v36.
  static constexpr size_t MAX_SHEETS = 64;
  static constexpr size_t MAX_SHEET_IMPORTS = 128;
  static constexpr uint32_t kFoldedSheets = 0;
  // A stylesheet's identity in the table: FNV-1a of its path in the EPUB as the book compiles it, unescaped and
  // normalised (a manifest href joined to the package's folder; resolveStylesheetHref); never kFoldedSheets.
  [[nodiscard]] static uint32_t sheetPathHash(std::string_view pathInEpub);
  // A stylesheet reference (an @import's url, a <link>'s href) as the path in the EPUB sheetPathHash takes: joined to
  // `baseDir` (the referring file's folder, with its trailing slash), or to the EPUB's root when it starts with '/',
  // then unescaped and normalised; its query and fragment dropped. False for what is not in the book: an empty
  // reference, a data: URI, a remote one.
  static bool resolveStylesheetHref(std::string_view baseDir, std::string_view href, std::string& out);
  // The table, loaded with the index (or staged by a compile); empty when there is none.
  [[nodiscard]] std::span<const SheetRange> sheetRanges() const { return {sheetRanges_.get(), sheetCount_}; }
  [[nodiscard]] std::span<const SheetImport> sheetImports() const { return {sheetImports_.get(), importCount_}; }
  // The rules cache holds a table of two sheets or more that the heap had no block for when it was loaded: every sheet
  // applies until it is loaded, which is not the scope of a chapter that links only some of them. A build then is
  // CSS-degraded (Section::scopeStylesheets), to be rebuilt; loadFromCache asks for the table again when it keeps the
  // index, as heap mode does from build to build.
  [[nodiscard]] bool sheetTableRefused() const { return sheetTableRefused_; }
  // This compile lost its table to the heap (the staged table's growth refused): Epub::parseCssFiles keeps no cache,
  // as for a stylesheet skipped on low heap, so that the next open compiles the book again. Written empty, the table
  // loaded as valid, and every chapter resolved against every sheet for as long as the cache lasted.
  [[nodiscard]] bool sheetTableLostToHeap() const { return sheetTableLostToHeap_; }

  // A chapter resolves against the stylesheets it links, and the sheets those import, as a browser does: a sheet only
  // some chapters link (an omnibus edition's part sheets) leaves the others alone. The links of a chapter's head, as a
  // scan of it reports them (HeadingCarry::Scanner's link hook, Section::scopeStylesheets): the sheets they name, one
  // bit each (sheetRanges()[i]), and whether one is not a sheet of the table or the head was not read whole.
  struct SheetLinks {
    const CssParser* css = nullptr;
    std::string_view baseDir;  // the linking file's folder, with its trailing slash
    uint64_t sheets = 0;
    bool unknown = false;  // the chapter cannot be scoped
  };
  // A <link>'s rel and href for the SheetLinks `links` points at (the scan's hook, so a void*): a stylesheet's href,
  // resolved against the links' baseDir (resolveStylesheetHref), sets its sheet's bit, or `unknown` when the table has
  // no such sheet. A link that is no stylesheet, or names nothing in the book (data:, a remote sheet), is passed over;
  // one not read `whole` sets `unknown`.
  static void addLink(void* links, std::string_view rel, std::string_view href, bool whole);
  // Scopes resolveStyle to the sheets `links` names, the sheets they import (to any depth) and the fold. The count of
  // sheets in scope, or 0 when every sheet applies, as before: a chapter that links none, or one the table does not
  // know (an odd path, a sheet the compile skipped), a book with no table, or a chapter that links them all.
  uint8_t scopeToSheets(const SheetLinks& links);
  // Every sheet applies again; also what clear() and loadFromCache() do, so that a scope ends with its build. An index
  // without the late rules stays, for the next chapter: whoever needs all of them asks loadFromCache() first.
  void clearSheetScope() {
    scopedSheets_ = 0;
    lateRulesWanted_ = true;
  }

 private:
  // The faces recorded so far, as the side file stores them (see fontFacesFile), and their count.
  std::string fontFaces_;
  uint8_t fontFaceCount_ = 0;
  void parseFontFace(std::string_view declarations);
  void saveFontFaces() const;

  // See backgroundImageFor. An empty path records an explicit `none`, which cancels an earlier
  // rule's picture for the same selector.
  struct BackgroundImageRule {
    std::string selector;
    std::string path;
    uint16_t order = 0;  // the rule's place in the stylesheets while they are compiled; the list is kept in this order
  };
  static constexpr size_t MAX_BACKGROUND_IMAGE_RULES = 32;
  // How many sheets with a kept place are still to be read. A `none` counts for as long as one is (its picture can come
  // yet), beside the pictures and as many of them.
  uint8_t placesToRead_ = 0;
  mutable std::vector<BackgroundImageRule> backgroundImages_;
  mutable bool backgroundImagesLoaded_ = false;
  std::string stylesheetDir_;
  // The same as an address, its percent signs escaped. The files of the pictures and the fonts keep the addresses as
  // the sheet writes them behind it, and who reads them decodes the whole.
  std::string sheetFolderAddress() const;
  void recordBackgroundImage(std::string_view selectorGroup, const std::string& path);
  void saveBackgroundImages() const;
  void loadBackgroundImages() const;

  // A rule's place in the stylesheets: rules of equal specificity apply in this order. Every
  // selector of one rule block shares it, and it counts on across stylesheets, so a later sheet's
  // rules come after an earlier sheet's. Saturates (rule blocks beyond 65535 tie, which only a
  // pathological sheet reaches: MAX_RULES caps the stored rules far below it).
  uint16_t nextRuleOrder_ = 0;
  // While a sheet is compiled in the place kept for it (SheetPlace): its last order, at which its rules tie, and the
  // order the compile goes on from after it. Otherwise UINT16_MAX, and unused.
  uint16_t lastRuleOrder_ = UINT16_MAX;
  uint16_t resumeRuleOrder_ = 0;
  struct OrderedStyle {
    CssStyle style;
    uint16_t order = 0;
  };

  // The sheet table (see SheetRange): staged while the sheets are compiled, or loaded with the index. Staged, each
  // array grows in steps, as the complex-rule table does: a book's few sheets cost a few dozen bytes, 64 sheets and
  // 128 imports 1.5 KB. On the heap (makeUniqueNoThrow), staged or loaded: the compile has no arena, its lent region
  // reaches only the finish, and a build's lent region has no room to spare beside the inflate ring and the picture
  // walk for a block that lives the whole build (docs/memory-allocation-strategy.md 8.2).
  mutable std::unique_ptr<SheetRange[]> sheetRanges_;
  mutable std::unique_ptr<SheetImport[]> sheetImports_;
  mutable uint8_t sheetCount_ = 0;
  mutable uint8_t sheetCapacity_ = 0;
  mutable uint8_t importCount_ = 0;
  mutable uint8_t importCapacity_ = 0;
  bool sheetTableDropped_ = false;          // a cap or the heap refused it: the compile writes an empty table
  bool sheetTableLostToHeap_ = false;       // see sheetTableLostToHeap()
  mutable bool sheetTableRefused_ = false;  // see sheetTableRefused(); freeSheetTable clears it
  // Where the sheet being read starts: in the rule order, and in the rules staged by a compile. A redeclaration merges
  // only into a rule of its own sheet, so that a record's order tells the sheet every one of its declarations came
  // from.
  uint16_t sheetFirstOrder_ = 0;
  uint16_t sheetFirstRule_ = 0;
  uint8_t currentSheet_ = 0;  // its index in the table
  // The sheets the chapter being built resolves against (scopeToSheets): bit i for sheetRanges()[i]; 0, every sheet.
  uint64_t scopedSheets_ = 0;
  void beginSheetRange(uint32_t pathHash);
  // Records the sheet an @import rule's prelude ("import url(x.css) screen") names, for the sheet being read. False
  // for an @namespace, which ends the imports (CSS Cascade 5); @charset and an @layer statement do not, nor does an
  // at-rule a browser does not know, which it drops.
  bool noteImport(std::string_view prelude);
  void dropSheetTable(const char* why);
  // dropSheetTable for a growth the heap refused, which the compile must not persist (sheetTableLostToHeap).
  void loseSheetTableToHeap();
  void freeSheetTable() const;
  // loadSheetTable again for the index loaded already, after a refusal (sheetTableRefused).
  void retrySheetTable() const;
  // The table as the rules cache ends (v36), after the rule records; false when a write failed.
  bool writeSheetTable(serialization::BufferedFileWriter& out) const;
  // Reads the table at the end of the open rules cache, which must not reach below `floor` (the end of the index), into
  // sheetRanges() and sheetImports(). Damaged: the file ends in no table that adds up.
  // Unread: the card failed a read, which says nothing about the file.
  enum class SheetTableLoad : uint8_t { Loaded, Damaged, NoMemory, Unread };
  SheetTableLoad loadSheetTable(FsFile& file, size_t floor) const;
  // Whether a rule of this order is in the scope (scopeToSheets), which is on: a rule before the first range is of no
  // named sheet.
  bool sheetApplies(uint16_t order) const;
  // The sheets of the table with this path hash, one bit each; 0 when it has none (the fold has no path).
  uint64_t sheetsOf(uint32_t pathHash) const;

  // Storage: maps normalized selector -> style properties. A multimap: a selector declared again
  // after other rules is kept as a second entry, because merging it into the first would move the
  // first's declarations past the rules in between (see processRuleBlockWithStyle).
  std::unordered_multimap<std::string, OrderedStyle> rulesBySelector_;

  std::string cachePath;

  // Disk-backed CSS dictionary index: FNV-1a hash of selector -> byte offset in cache file.
  // Flat sorted array — 8 bytes per entry vs ~60 bytes for unordered_map node.
  // At 1500 rules: ~12 KB instead of ~96 KB. Binary search on hot path.
  // The hash is only a candidate filter: lookups re-read the length-prefixed selector
  // at `offset` and compare it to the query, so a 32-bit collision costs one extra
  // disk read instead of resolving the wrong style.
  struct SelectorEntry {
    uint32_t hash;    // FNV-1a 32-bit of the normalized selector string
    uint32_t offset;  // byte offset of the rule record (selector + payload) in the cache file
  };
  // In place of an entry's offset, once the card did not give its record: no record starts there.
  static constexpr uint32_t UNREAD_RECORD = 0;
  static_assert(sizeof(SelectorEntry) == CSS_INDEX_BYTES_PER_RULE,
                "SelectorEntry size changed — update CSS_INDEX_BYTES_PER_RULE so heap gates stay calibrated");
  mutable bool cacheIndexLoaded_ = false;
  // Arena mode loads the ruleset exactly once, at the build's setup. A lookup that finds the
  // index missing afterwards must not reload it: the load reserves and commits a block, which
  // mid-parse would sit above the parser's open page block and be rewound with it (memory
  // audit 2026-09, L3) -- and a load that failed at setup would otherwise be retried, and
  // bump-allocate again, on every lookup.
  mutable bool arenaLoadAttempted_ = false;
  mutable bool rulesRefused_ = false;  // see rulesRefused()
  // There is no rules cache file: the book's stylesheets do not compile on this board, or are yet to be. Lookups leave
  // the card alone until the next loadFromCache() or compile: each of them, one an element and two more a class,
  // searched the book's folder for it. A file that is there and does not open or load is not missing.
  mutable bool cacheMissing_ = false;
  // The sheets that were read last (SheetPlace): the cache holds fileRuleCount_ rules, the last lateRuleCount_ of them
  // from these sheets (bit i for sheetRanges()[i]), whose records start at lateRecords_.
  mutable uint16_t fileRuleCount_ = 0;
  mutable uint16_t lateRuleCount_ = 0;
  mutable uint64_t lateSheets_ = 0;
  mutable uint32_t lateRecords_ = 0;
  bool lateRulesWanted_ = true;        // by the last loadFromCache, and by a loadLateRules after it
  mutable bool lateSheetCut_ = false;  // see cutLateSheet(); restored by the cache load, as is the next
  mutable bool lateSheetRetried_ = false;
  mutable uint32_t totalSelectorCandidates_ = 0;
  mutable uint32_t unsupportedSelectorSkips_ = 0;

  // Phase-2 arena mode (see setIndexArena/setLeanResolve). When indexArena_ is set,
  // ensureCacheIndexLoaded() puts the ruleset in arena memory (not on the heap) using
  // one of two layouts, decided by what fits — mirroring FreeInkBook's resident ruleset
  // (libs/book/FreeInkBook/src/css/Css.cpp) as far as witchhunt's ~108 B CssStyle allows:
  //   - RESIDENT (preferred): a sorted {hash, styleOff} index (RuleRun::resident) plus a pool of
  //     DISTINCT styles (RuleRun::stylePool), each SPARSE-COMPRESSED (only the fields the CSS
  //     'defined' mask flags — a real rule sets 1-4 of 24 properties, vs ~108 B for the full
  //     struct). Identical styles are deduplicated (Calibre emits hundreds of differently-named
  //     classes with byte-identical declarations). Compression + dedup together let a large or
  //     repetitive stylesheet that a flat {hash, CssStyle} array couldn't hold resolve in RAM
  //     with zero disk reads; styles decompress on lookup (build-time, ~microseconds).
  //   - INDEX-only (fallback when even the compressed pool won't fit): the sorted 8 B/rule
  //     SelectorEntry index (RuleRun::index); payloads are read from disk on demand.
  // All are non-owning views into arena memory (the arena resets per build); the parser
  // drops them on clear()/clearCaches() and reloads on the next resolve.
  struct ResidentEntry {
    uint32_t hash;      // FNV-1a of the normalized selector (same as SelectorEntry::hash)
    uint16_t styleOff;  // byte offset of this rule's compressed style within RuleRun::stylePool
    uint16_t order;     // the rule's source order (see nextRuleOrder_)
  };  // 8 B with no padding; a pool past 64 KB cannot be addressed and falls back to INDEX-only
  BuildArena* indexArena_ = nullptr;
  // Loaded rules, `count` entries sorted by hash: `resident` or `index`, never both. In the region, or on the heap.
  struct RuleRun {
    uint16_t count = 0;
    uint16_t styleCount = 0;  // distinct style records in the pool
    uint32_t poolBytes = 0;   // bytes used by the compressed pool
    const ResidentEntry* resident = nullptr;
    const uint8_t* stylePool = nullptr;  // distinct styles, sparse-compressed, length-prefixed
    SelectorEntry* index = nullptr;
    bool unread = false;  // the index has an UNREAD_RECORD: clearCaches() does not keep it
    std::unique_ptr<SelectorEntry[]> onHeap;
  };
  // Two, so that the late rules come beside the others and nothing is moved, read again or held twice.
  mutable RuleRun own_;
  mutable RuleRun late_;
  bool leanResolve_ = false;

  // The own or the late rules of the open cache file, whose header and complex rules are read. False leaves the run
  // empty, and rulesRefused_ says whether it was the memory.
  bool loadRun(FsFile& file, RuleRun& run) const;
  // Stream `count` rules, whose records start at `records`, into the arena as a sorted {hash, styleIdx} index plus a
  // pool of distinct CssStyles (RESIDENT mode; identical styles deduplicated). Returns false if the arena can't hold
  // it (caller then tries INDEX-only).
  bool loadArenaResident(FsFile& file, RuleRun& run, uint16_t count, uint32_t records) const;
  // Forget the current ruleset view (on the heap or either arena layout) so
  // ensureCacheIndexLoaded() reloads it.
  void dropIndex() const;

  static uint32_t selectorHash(std::string_view s);

  // Bounded hot cache of most recently used rules. Holds only selectors with a single rule: one
  // declared again further down has several, and is always read from the index.
  mutable std::list<std::string> hotRuleLru_;
  mutable std::unordered_map<std::string, std::pair<OrderedStyle, std::list<std::string>::iterator>> hotRuleCache_;
  mutable std::unordered_set<std::string> negativeRuleCache_;
  mutable ResolveStats resolveStats_;
  // Set while parsing when a selector matches on an id, and restored from the cache header
  // otherwise. Conservative default: assume ids matter until something says they do not.
  mutable bool hasIdSelectors_ = true;        // mutable: restored by the const cache-index load
  mutable bool rulesTruncated_ = false;       // see rulesTruncated(); restored by the cache load
  mutable bool hasFirstLetterRules_ = false;  // see hasFirstLetterRules(); restored by the cache load
  // resolveStyle's lookups, for the element itself (`pseudo` empty) or its ::first-letter (each key with it appended,
  // and the complex rules marked as a first letter's).
  CssStyle resolve(const std::string& tagName, const std::string& classAttr, const std::string& idAttr,
                   const Ancestry* ancestry, bool* dependsOnAncestors, std::string_view pseudo) const;

  bool compileModeActive_ = false;
  bool compileModeFailed_ = false;
  std::string compileTempPath_;
  FsFile compileTempFile_;
  // Every rule staged so far, in the order of the records in the staging file: that of `order`, but for the sheets read
  // last. The selectors stay in that file: a map of them took 48 to 80 B a rule from the heap of a first open, and 700
  // rules restarted the X3 (2026-12-26).
  struct StagedRule {
    uint32_t hash;    // of its selector
    uint32_t offset;  // of its record
    uint16_t order;
  };
  // The most rules a book's stylesheets give; the ones after them are left out (rulesTruncated()).
  static constexpr size_t MAX_RULES = 1500;
  ChunkedVector<StagedRule, 64, 128, MAX_RULES> stagedRules_;
  uint16_t firstLateRule_ = 0;  // where those of the sheets read last start in it, when lateSheets_ names one
  // Merges `style` onto the rule declared for the same selector right before it, if there is one, and takes that rule
  // off stagedRules_: the caller stages the two as one.
  void mergeIntoRuleBefore(const std::string& selector, uint32_t hash, uint16_t order, CssStyle& style);

  // Reused scratch for the selector currently being processed (processRuleBlockWithStyle).
  // A member rather than a local so its buffer survives across selectors AND across rule
  // blocks: the parse then costs one growth for the whole stylesheet instead of a fresh heap
  // string per selector. Only valid inside processRuleBlockWithStyle.
  std::string selectorKeyBuf_;

  // Internal parsing helpers
  void processRuleBlockWithStyle(std::string_view selectorGroup, const CssStyle& style);
  static CssStyle parseDeclarations(std::string_view declBlock);
  static void parseDeclarationIntoStyle(std::string_view decl, CssStyle& style, std::string& propNameBuf,
                                        std::string& propValueBuf);

  // Individual property value parsers
  // Take string_view and do NOT normalize — every caller already passes normalized text, and
  // normalized() is idempotent. See the note above the definitions in CssParser.cpp.
  static CssTextAlign interpretAlignment(std::string_view val);
  static CssFontStyle interpretFontStyle(std::string_view val);
  static CssFontWeight interpretFontWeight(std::string_view val);
  static CssTextDecoration interpretDecoration(std::string_view val);
  /** text-emphasis-style / text-emphasis (a colour is ignored): the TextEmphasis mark, 0 for `none`; nullopt for a
   *  string mark, an unknown keyword or no keyword at all. */
  static std::optional<uint8_t> parseTextEmphasisStyle(std::string_view value);
  static CssLength interpretLength(std::string_view val);
  /** Returns true only when a numeric length was parsed (e.g. 2em, 50%, 100vh). False for auto/inherit/initial. */
  static bool tryInterpretLength(std::string_view val, CssLength& out);
  /** width:/height: on an image. Returns true when the declaration applies, with `out` holding
   *  either the length or the CssUnit::Auto marker; false for values we ignore. */
  static bool interpretImageSize(std::string_view val, CssLength& out);
  /** line-height as a multiple of the element's font size, 0 for normal; false for inherit, unset and no length. */
  static bool interpretLineHeight(std::string_view val, TextScale& em);
  // vertical-align as a length (CssStyle::verticalAlignShift and verticalAlignPercent); false for anything else.
  static bool interpretVerticalAlignLength(std::string_view val, int8_t& shift, bool& percent);
  // How text runs. Each leaves `out` alone and returns false for inherit, unset, revert and values it does not know,
  // which leaves the property unset: the element takes its parent's value where the property is inherited.
  static bool interpretWritingMode(std::string_view val, CssWritingMode& out);
  static bool interpretTextCombine(std::string_view val, CssTextCombine& out);
  static bool interpretDirection(std::string_view val, CssDirection& out);
  static bool interpretUnicodeBidi(std::string_view val, CssUnicodeBidi& out);
  static bool interpretWhiteSpace(std::string_view val, CssWhiteSpace& out);
  static bool interpretTextTransform(std::string_view val, CssTextTransform& out);
  // initial-letter: normal | <size> [<sink> | drop | raise], into a CssInitialLetter byte. False for inherit, unset and
  // what it does not read. Not inherited: unset is `normal`.
  static bool interpretInitialLetter(std::string_view val, uint8_t& out);

  // String utilities
  static std::string normalized(const std::string& s);
  static void normalizedInto(std::string_view s, std::string& out);
  static std::vector<std::string> splitWhitespace(const std::string& s);

  // On-demand rule loading helpers
  bool ensureCacheIndexLoaded() const;
  // resolveStyle's accumulator: every matching rule is merged into it ranked by specificity, then
  // source order (CssStyle::applyOver with ranks), so lookups may run in any order.
  struct Cascade;
  // Merges every rule stored for `selector` into `cascade` at `specificity`; true when any matched.
  bool lookupRules(const std::string& selector, uint32_t specificity, Cascade& cascade,
                   bool allowDiskLookup = true) const;
  enum class RuleRead : uint8_t { Rule, OtherSelector, CardFailed };
  RuleRead readRuleFromDiskAtOffset(uint32_t ruleOffset, const std::string& selector, CssStyle& outStyle,
                                    uint16_t& outOrder) const;
  static bool readCssStylePayload(FsFile& file, CssStyle& style);
  static bool readCssStylePayload(serialization::BufferedFileReader& in, CssStyle& style);
  // A payload's CSS_FIXED_STYLE_BYTES bytes, as readCssStylePayload reads them, into `style`.
  static bool decodeCssStylePayload(const uint8_t* bytes, CssStyle& style);
  static void writeCssStylePayload(FsFile& file, const CssStyle& style);
  // The payload writeCssStylePayload writes, into `out` (CSS_FIXED_STYLE_BYTES); its length.
  static size_t encodeCssStylePayload(const CssStyle& style, uint8_t* out);
  // A rule record, the unit of the cache file and the compile staging file:
  // selectorLen(2) selector order(2) style payload.
  static void writeRuleRecord(FsFile& file, const std::string& selector, uint16_t order, const CssStyle& style);
  // complexTableBytes(2) and the complex-rule table, as the cache header ends.
  void writeComplexTable(FsFile& file) const;
  // endCacheCompile's copy of the staged rules into the cache file, and its index.
  bool writeCompiledCache(FsFile& outFile, FsFile& tempFile, BuildArena* scratch);
  void touchHotRule(const std::string& selector) const;
  void cacheHotRule(const std::string& selector, const OrderedStyle& rule) const;

  // --- Complex rules (v23) ---
  // Selectors the hashed index cannot key -- a compound of several parts (.a.b, p.a.b, p#id.a), the
  // universal `*`, and (v25) descendant and child selectors -- live in a small table of their own,
  // matched by a scan per element. Only a sheet that has them pays: resolveStyle skips the scan
  // when the table is empty. The table is
  // held in RAM in every mode, built on the heap while parsing and loaded with the index (heap, or
  // the build arena), because it is small and capped (MAX_COMPLEX_BYTES), and resolving from it
  // must not cost a disk read per element. One contiguous block:
  //   compoundCount(1) ruleCount(1) compoundBytes(2)
  //   compounds: the distinct compounds, each flags(1) [tag(4)] [id(4)] class(4)...
  //              (flags 0x80 element name, 0x40 id, low 3 bits the class count; names are
  //              selectorHash of the element name lowercased, of class and id names as written, classes sorted so equal
  //              compounds are equal bytes). An element matches a compound when it has every part; bit i of an
  //              element's compound mask says it matches compound i.
  //   rules:     order(2) specificity(2) steps(1) styleLen(1) step(steps) compressed style(styleLen)
  //              (v35) the steps byte's high bit marks a ::first-letter rule, the style of the subject's first
  //              letter, not of the subject (resolveFirstLetterStyle); its low 4 bits are the step count.
  //              (v25) the steps are the selector's compounds right to left, the subject first:
  //              each the compound index (low 6 bits) and, from the second on, 0x40 when it must
  //              be the parent of the step before it (`>`) rather than any ancestor (a space).
  // The pointer is the heap block (parse or heap-mode load) or the arena copy; nullptr = no table.
  mutable std::unique_ptr<uint8_t[]> complexHeap_;
  mutable const uint8_t* complexArena_ = nullptr;
  mutable uint16_t complexBytes_ = 0;
  mutable uint16_t complexCapacity_ = 0;  // of complexHeap_ while parsing
  const uint8_t* complexTable() const { return complexArena_ ? complexArena_ : complexHeap_.get(); }
  // Adds a compound selector to the table, the ::first-letter of what it matches with `firstLetter`; false (the
  // selector is then unsupported) for anything that is not one, or when a cap is reached.
  bool addComplexRule(std::string_view selector, const CssStyle& style, uint16_t order, bool firstLetter = false);
  bool growComplexTable(size_t needed);
  // The element's compound mask from its names, hashed like the table's (selectorHash of the
  // element name lowercased, of class and id names as written); idHash is nullptr without an id.
  uint64_t matchCompounds(uint32_t tagHash, const uint32_t* idHash, const uint32_t* classHashes,
                          size_t classCount) const;
  // Merges the complex rules that match the element (its compound mask `self`, its ancestors in
  // `ancestry`) into `cascade`: the element's own, or with `firstLetter` those of its ::first-letter.
  void applyComplexRules(uint64_t self, const Ancestry* ancestry, Cascade& cascade, bool* dependsOnAncestors,
                         bool firstLetter) const;
};
