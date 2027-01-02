#pragma once

#include <BuildArena.h>
#include <NorFlash.h>

#include <cstdint>
#include <functional>
#include <memory>

#include "EpdFont.h"
#include "EpdFontData.h"
#include "FlashGlyphStore.h"
#include "GlyphProvider.h"
#include "ShapingFace.h"
#include "TtfFace.h"
#include "TtfFamily.h"
#include "TtfOpenType.h"
#include "TtfRasterizer.h"

class TtfFontSet;

/// One TrueType family drawn from the glyph store (spec 3.2). In flash mode every style's whole TTF is copied into
/// the `spiffs` partition when the family is installed, and read there in place; in SD mode only its tables are,
/// and the outlines are read from the file on the card (spec 5.1). A glyph is rendered the first time it is looked
/// up and stored, so later lookups, in this session and the next, read it from flash in either mode. It belongs to a
/// TtfFontSet, the families installed together, whose store and scratch block it shares.
///
/// It serves the body size and, on demand, native sizes (headings, CSS sizes, drop caps at their own pixel size):
/// each size is an EpdFontData without tables for each style the family draws, so every lookup goes to a per-style
/// GlyphProvider adapter, and has its own entry in the store's face table. Kerning comes from the font's GPOS (or
/// legacy kern) table through the store's pair index, and the fi/fl/ff/ffi/ffl ligatures from its GSUB table
/// (spec 5.4).
///
/// Not thread-safe: every call runs under RenderLock (spec 3.4).
class TtfFont {
 public:
  /// The largest reader size: the scratch block is planned for it, and setBodySize() refuses anything larger.
  static constexpr uint8_t kMaxPointSize = 26;
  /// Native sizes, in whole pixels per em. The scratch block is planned for the largest: its output region then
  /// holds any glyph up to 4 KB, and a glyph's top stays inside EpdGlyphRef's int8. Larger text is drawn from the
  /// largest size scaled.
  static constexpr uint8_t kMinNativePx = 10;
  static constexpr uint8_t kMaxNativePx = 120;
  /// Native sizes held at once, until dropNativeSizes().
  static constexpr uint8_t kMaxNativeSizes = 16;

  /// Supplied by the app; all may stay null (host tests).
  struct Hooks {
    bool (*renderLockHeld)() = nullptr;  ///< debug check of spec 3.4, logged once when false
    void (*yield)() = nullptr;           ///< called between glyphs and between install chunks
    /// Frees what the app can spare when a miss's memory does not fit the heap (the built-in fonts' page caches),
    /// before the miss asks once more. True when it freed something.
    bool (*reclaim)() = nullptr;
    /// Milliseconds since boot, to time a wipe, a room and an install (TtfFontSet::storeEvents()); without it they are
    /// counted untimed.
    uint32_t (*nowMs)() = nullptr;
    /// Whether a glyph drawn now counts as a use for the store's reclaims: the app answers true in the renderer's
    /// black-and-white pass, the first of a page's passes. Null counts every draw.
    bool (*countsDraw)() = nullptr;
    /// MMU pages another mapping needs while the store is open (on the C3, the largest hyphenation trie the flash
    /// holds: HyphenationPacks::triePagesToKeep()). The install plans them out of the log
    /// (glyphstore::PlanInput::reservedMapPages), and a load installs again a store whose log leaves fewer than a plan
    /// for today would. Null reserves none.
    uint32_t (*reservedMapPages)() = nullptr;
  };
  static void setHooks(const Hooks& hooks);

  ~TtfFont();
  TtfFont(const TtfFont&) = delete;
  TtfFont& operator=(const TtfFont&) = delete;

  /// Serves `pointSize`: the face metrics at that size, and its face index in the store. False when it is 0
  /// or over kMaxPointSize, or its line height does not fit EpdFontData (advanceY over 255). `weight`: the Font Weight
  /// step every style is drawn at (docs/design/font-weight.md), at most ttf::kMaxWeight: strokes grow on both axes, and
  /// advances with them, but for a Chinese character's and a shaped run's. The line height stays.
  bool setBodySize(uint8_t pointSize, uint8_t weight = 0);
  uint8_t bodySize() const { return pointSize_; }
  uint8_t bodyWeight() const { return body_.weight; }
  /// The body face's font for `style`; nullptr for a style the family lacks (EpdFontFamily then falls back). A family
  /// none of whose files is bold draws bold, and bold italic without a file of its own, emboldened (spec 7.1). A family
  /// none of whose files is italic draws italic, and bold italic without a file of its own, slanted (spec 7.4).
  const EpdFont* font(uint8_t style) const;
  /// Whether `style` is drawn emboldened from another style's file (spec 7.1).
  bool emboldened(const uint8_t style) const { return style < 4 && (emboldened_ & (1u << style)) != 0; }
  /// Whether `style` is drawn slanted from another style's file (spec 7.4).
  bool slanted(const uint8_t style) const { return style < 4 && (slanted_ & (1u << style)) != 0; }
  /// Whether `style` is drawn from another style's file, emboldened or slanted.
  bool synthetic(const uint8_t style) const { return emboldened(style) || slanted(style); }
  /// The body face's pixels per em (26.6), which native sizes are measured against; 0 before setBodySize().
  uint32_t bodyPpem() const { return body_.ppem; }
  /// The family's largest native size: kMaxNativePx, or less when its tallest glyph (head.yMax) or the furthest
  /// left it reaches (head.xMin) would not fit EpdGlyphRef's int8 there. Larger text is this size scaled.
  uint8_t maxNativePx() const { return maxNativePx_; }

  /// The fonts of the native size `px` (whole pixels per em) at the Font Weight step `weight`, by style, made on first
  /// use; nullptr for a style the family lacks. When all kMaxNativeSizes are held, or memory is short, the nearest size
  /// held at that step serves instead: `servedPpem` (26.6) says which, so the caller can scale it to `px`. False, with
  /// `fonts` untouched, when `px` is outside kMinNativePx..kMaxNativePx, a line height does not fit EpdFontData, or no
  /// size can serve. They live until dropNativeSizes() or the font's end.
  bool nativeFonts(uint8_t px, const EpdFont* (&fonts)[4], uint32_t* servedPpem = nullptr, uint8_t weight = 0);
  /// Whether the regular style's cmap maps `codepoint`: a lookup in its tables, nothing rendered.
  bool mapsCodepoint(uint32_t codepoint);
  /// Frees every native size, and the set's ring with them. Only once nothing refers to their fonts any more
  /// (their font IDs removed) and no glyph of the set is in use.
  void dropNativeSizes();
  uint8_t nativeSizeCount() const;

  /// New glyphs are drawn without being stored until room is made (or the next wipe): the set's store filled up, or a
  /// write failed.
  bool ringMode() const;
  /// A style of the family reads its outlines from its file on the card (SD mode): that file stays open while the
  /// set is loaded.
  bool readsCard() const;

  uint32_t renders() const { return renders_; }
  uint32_t storeHits() const { return hits_; }
  /// Pairs whose kerning was worked out from the font, not read from the store.
  uint32_t kernLookups() const { return kernLookups_; }

  /// The kerning between two codepoints of `style` at the body size, in 4.4 pixels (EpdFont's unit).
  int8_t kerning(uint8_t style, uint32_t left, uint32_t right) { return kerning(body_, style, left, right); }

  // The body size's glyphs, as its per-style adapters see them.
  const EpdGlyph* glyph(uint8_t style, uint32_t codepoint) { return glyph(body_, style, codepoint); }
  bool ownsBitmap(const EpdGlyph* glyph, const uint8_t*& bitmap) const;
  void prefetch(uint8_t style, const char* utf8Text) { prefetch(body_, style, utf8Text); }

  /// The shaping face of the file that draws `style` (a synthetic style's source's): its tables where the glyph store
  /// maps them, shaped in place. Made on first ask and kept until TtfFontSet::releaseShapingFaces() or the set's next
  /// load; nullptr for a style the family does not draw, or without the memory: then `*refused` is set too (when
  /// `refused` is not null; it is left as it is otherwise). Under RenderLock.
  ShapingFace* shapingFace(uint8_t style, bool* refused = nullptr);
  /// Whether the shaping face of the file that draws `style` is made now: shapingFace() would hand it out, not make it.
  bool holdsShapingFace(uint8_t style) const {
    const Style* const file = styleAt(style);
    return file && file->shaping;
  }

 private:
  friend class TtfFontSet;
  friend struct TtfFontTestAccess;  // host tests: the style choice, run again
  struct Size;
  class FileShapingFace;

  class StyleProvider final : public GlyphProvider {
   public:
    TtfFont* owner = nullptr;
    Size* size = nullptr;
    uint8_t style = 0;
    const EpdGlyph* missGlyph(const uint32_t codepoint) override { return owner->glyph(*size, style, codepoint); }
    bool hasGlyph(const uint32_t codepoint) override { return owner->hasGlyph(*size, style, codepoint); }
    bool ownsBitmap(const EpdGlyph* glyph, const uint8_t*& bitmap) const override {
      return owner->ownsBitmap(glyph, bitmap);
    }
    void prefetch(const char* utf8Text) override { owner->prefetch(*size, style, utf8Text); }
    bool hasNativeItalic(const uint8_t requested) const override {
      // A Regular + Italic family emboldens both files. Only a synthetic slant lacks an italic source.
      return requested == style && (style & 2) && !owner->slanted(style);
    }
    bool drawsGlyphKeys() const override { return true; }
    void prefetchGlyphs(const uint16_t* glyphs, const size_t count) override {
      owner->prefetchGlyphs(*size, style, glyphs, count);
    }
    int8_t kerning(const uint32_t leftCp, const uint32_t rightCp) override {
      return owner->kerning(*size, style, leftCp, rightCp);
    }
    ShapingFace* shapingFace(uint32_t* ppem26_6, bool* refused) override {
      *ppem26_6 = size->ppem;
      return owner->shapingFace(style, refused);
    }
    bool holdsShapingFace() const override { return owner->holdsShapingFace(style); }
  };

  /// One pixel size at one weight: its index in the store's face table and the fonts of the family's styles. Never
  /// copied or moved: each font points at its own data, and each provider at its size.
  struct Size {
    struct StyleFont {
      EpdFontData data{};
      EpdFont font{&data};
      StyleProvider provider;
    };
    Size() = default;
    Size(const Size&) = delete;
    Size& operator=(const Size&) = delete;

    uint32_t ppem = 0;   // 26.6; 0 until configured
    uint8_t weight = 0;  // the Font Weight step
    uint8_t index = 0;
    bool indexValid = false;
    bool claimTried = false;  // in store generation `generation`
    uint32_t generation = 0;
    // One for each style the family draws, where slot_ says: the body's made at load, a native size's with it.
    std::unique_ptr<StyleFont[]> styles;
  };

  // A style's file, shared by every size.
  struct Style {
    bool present = false;
    bool onCard = false;  // SD mode: the block holds the tables, `sd` the outlines on the card
    uint8_t block = 0;    // the store's style block
    uint32_t bytes = 0;   // the block's
    // The file's (StyleInfo::fileSize). A flash-mode block is the file, then any CPac: the engine reads this much.
    uint32_t fileBytes = 0;
    ttf::SdRange sd;
    ttf::Face face;
    ttf::Kerning kerning;
    ttf::Ligatures ligatures;  // every size's EpdFontData points at its pairs
    // Made on the first shapingFace() and freed by releaseShapingFaces(): a loaded family holds none.
    std::unique_ptr<ShapingFace> shaping;
    // Left codepoints found to kern with nothing, or that the face has no glyph for. Their pairs are never stored
    // (spec 8.1), yet the space before every word asks for one, so they are remembered: one bit each below
    // kUncoveredEnd (Latin), and above it the last kUncoveredHigh distinct ones, direct-mapped, a newcomer taking the
    // slot. Without the second set every Hebrew, Arabic or Indic letter that kerns with nothing read the font's GPOS
    // again with every word: 4,300 reads a Hebrew chapter in its own font, 17,000 when a Latin body font's fallback
    // face drew it (X3, 2026-11-08; 325 and 403 ms of kerning against the Latin twin's 80).
    static constexpr uint32_t kUncoveredEnd = 0x250;
    static constexpr uint32_t kUncoveredHigh = 64;
    uint8_t uncoveredLeft[kUncoveredEnd / 8] = {};
    uint16_t uncoveredHigh[kUncoveredHigh] = {};  // 0: empty (U+0000 is below kUncoveredEnd)

    static uint32_t uncoveredSlot(const uint32_t left) { return (left * 2654435761u) >> 26; }  // 6 bits: 64 slots
    bool knownUncovered(const uint32_t left) const {
      if (left < kUncoveredEnd) return (uncoveredLeft[left >> 3] >> (left & 7) & 1) != 0;
      return left <= 0xFFFF && uncoveredHigh[uncoveredSlot(left)] == left;
    }
    void markUncovered(const uint32_t left) {
      if (left < kUncoveredEnd) {
        uncoveredLeft[left >> 3] |= static_cast<uint8_t>(1u << (left & 7));
      } else if (left <= 0xFFFF) {
        uncoveredHigh[uncoveredSlot(left)] = static_cast<uint16_t>(left);
      }
    }
  };

  // What opening the installed styles found: MapFailed means a style's block cannot be mapped (the budget shrank
  // since the install); Changed, an SD-mode style's file on the card is not the one installed; Failed, no usable
  // regular style, an unreadable header, or an SD-mode style's file that could not be checked for now (no memory, a
  // card read: TtfFontSet::failedForNow()), which is never a reason to install again.
  enum class StylesResult : uint8_t { Ok, MapFailed, Changed, Failed };

  TtfFont(TtfFontSet& set, uint8_t family) : set_(set), family_(family) {}
  // The file that draws `style`: its own, or a synthetic style's source's; nullptr when none does.
  Style* styleAt(const uint8_t style) const {
    return style < 4 && source_[style] != kNoSlot ? &styles_[fileSlot_[source_[style]]] : nullptr;
  }
  // Whether the family draws `style`: the file that draws it is one the engine reads.
  bool draws(const uint8_t style) const {
    const Style* const found = styleAt(style);
    return found && found->present;
  }
  StylesResult openStyles(const ttf::FileSource (&files)[4], uint8_t& block, ttf::ScratchPlan* plan);
  void releaseShapingFaces();
  void chooseSynthetic();
  bool fontBytes(uint8_t style, FontBytes* bytes);
  bool configure(Size& size, uint32_t ppem, uint8_t weight);
  void rebase(Size& size);
  Size* nativeSize(uint8_t px, uint8_t weight);
  Size* nearestNative(uint32_t ppem, uint8_t weight);
  bool claimSize(Size& size);
  bool storeKey(Size& size, uint8_t style, uint32_t codepoint, uint32_t* key);
  const EpdGlyph* glyph(Size& size, uint8_t style, uint32_t codepoint);
  // Whether glyph() has something to draw, from the store or the cmap: nothing is rendered.
  bool hasGlyph(Size& size, uint8_t style, uint32_t codepoint);
  int8_t kerning(const Size& size, uint8_t drawn, uint32_t left, uint32_t right);
  void prefetch(Size& size, uint8_t style, const char* utf8Text);
  // The glyph-ID prefetch: prefetch()'s rules for the glyph keys of `glyphs`.
  void prefetchGlyphs(Size& size, uint8_t style, const uint16_t* glyphs, size_t count);
  // Renders the first `count` of the set's pending glyphs in one batch, in glyph order, and stores them.
  void renderPending(const Size& size, uint8_t style, uint8_t count, FontBytes& bytes);
  const EpdGlyph* render(const Size& size, uint8_t style, uint32_t codepoint, bool haveKey, uint32_t key);
  ttf::Status load(FontBytes& bytes, const ttf::Face& face, uint16_t index, const Size& size, uint8_t style,
                   uint32_t codepoint, EpdGlyph* metrics);

  TtfFontSet& set_;
  uint8_t family_;  // its index in the set: in its face entries and pair slots
  // Only the styles the family has a file for, a book's accent family often one or two (each style ~260 B, and its
  // font in every size ~130 B): fileSlot_ gives a file's place in them. Each size has a font only for each style the
  // family draws, a synthetic one too: slot_ gives its place there. source_ is the style whose file draws a style:
  // its own, or for a synthetic style the regular, the italic or the bold. Made at load.
  static constexpr uint8_t kNoSlot = 0xFF;
  std::unique_ptr<Style[]> styles_;
  uint8_t fileSlot_[4] = {kNoSlot, kNoSlot, kNoSlot, kNoSlot};
  uint8_t slot_[4] = {kNoSlot, kNoSlot, kNoSlot, kNoSlot};
  uint8_t source_[4] = {kNoSlot, kNoSlot, kNoSlot, kNoSlot};
  uint8_t styleCount_ = 0;  // files: styles_'s length
  uint8_t fontCount_ = 0;   // each size's fonts
  uint8_t emboldened_ = 0;  // emboldened(): one bit per style
  uint8_t slanted_ = 0;     // slanted(): one bit per style
  Size body_;
  uint8_t pointSize_ = 0;
  std::unique_ptr<Size> native_[kMaxNativeSizes];
  uint8_t maxNativePx_ = kMaxNativePx;
  uint32_t renders_ = 0;
  uint32_t hits_ = 0;
  uint32_t kernLookups_ = 0;
};

/// The TrueType families drawn together from one glyph store (spec 11.1): the reader's body family, and a book's
/// accent families beside it. Their styles are installed together, the set's identity (ttf::setIdentity) telling the
/// store which set it holds, and their glyphs share its log, index and face table. Only one renders at a time
/// (RenderLock), so they share one scratch block, sized for the largest of their styles, one ring and one prefetch
/// list: an accent family costs its faces and tables, never a second block.
///
/// What only a miss needs (spec 5.3), the scratch block and SD mode's page cache, is made for the first glyph drawn
/// that the store does not hold, never at load: a page drawn from the store needs none of it. A lookup takes it from
/// the region lent to the misses for that lookup alone (glyph_miss::Scope, a section build's arena) when it has room,
/// else from the heap, where it stays until releaseMissMemory(). One that cannot be had is counted
/// (glyph_miss::starvedCount) and drawn as missing.
///
/// Not thread-safe: every call runs under RenderLock (spec 3.4).
class TtfFontSet {
 public:
  /// The body's family and three accent families (Publisher Fonts): the store's eight style blocks hold a body of
  /// four styles and three one-style families, and its face table (32 faces) the body's sizes and a few of each.
  static constexpr uint8_t kMaxFamilies = 4;
  static constexpr uint8_t kRingSlots = 8;
  /// The ring's bitmaps together, at most: a native size's glyphs are large.
  static constexpr uint32_t kRingBudgetBytes = 8192;
  /// Missing glyphs one prefetch() or glyph-ID prefetch call renders at most; the rest render as they are looked up.
  static constexpr uint8_t kPrefetchGlyphs = 64;

  /// One family's files by style (size 0: the family has no such style).
  using Files = ttf::FileSource[4];
  /// Whether load() may install the set. Never opens only a store that holds the set already, as a set loaded again
  /// after the reader's memory ladder freed it does: no erase, no copy and no pending wipe, nothing in the way of
  /// the page it is drawing.
  enum class Install : uint8_t { IfNeeded, Never };

  explicit TtfFontSet(NorFlash& flash);
  TtfFontSet(const TtfFontSet&) = delete;
  TtfFontSet& operator=(const TtfFontSet&) = delete;

  /// Opens the store for these families, in this order, under the set's `identity`. When the partition holds no
  /// store, another set's, one whose mappings no longer fit, or one whose SD-mode file changed, installs it first:
  /// calls `onBusy`, then copies every family's styles. Flash mode while the whole set fits; past that the families
  /// go to SD mode from the last (the least used accent) on, the body last of all. Finishes a pending wipe, behind
  /// `onBusy` too. False when the set cannot be drawn: a family without a regular style or with one the engine
  /// cannot read, more than the partition holds in SD mode, or out of memory; with Install::Never, also a set the
  /// store does not hold as it is. An SD-mode style reads its outlines through its FileSource for as long as the set
  /// is loaded: those files must stay open until then.
  bool load(const Files* families, uint8_t count, const uint8_t identity[glyphstore::kIdentityBytes],
            const std::function<void()>& onBusy = {}, Install install = Install::IfNeeded);
  /// The last load() failed for now: no memory, or a card read failed. Loading fewer families would not help, and
  /// would install another set over this one: load the same set again later. The store is then as the next load wants
  /// it: as it was (nothing erased), or holding this set whole when the install finished and opening it failed for
  /// now, which the next load opens; only a read that failed in the copy, after the erase, leaves it not installed,
  /// and the next load installs the same set again.
  bool failedForNow() const { return failedForNow_; }
  uint8_t familyCount() const { return count_; }
  /// The set's family `family`, in load()'s order; nullptr past familyCount().
  TtfFont* font(uint8_t family) const { return family < count_ ? fonts_[family].get() : nullptr; }

  /// Runs a pending wipe (a write failed, or the face table filled), calling `onBusy` first. Only where no glyph record
  /// of the set is in use: at a chapter or book open (load(), makeRoom() with Open). True when a wipe ran. False, doing
  /// nothing, while the `renderLockHeld` hook says the lock is not held: a lookup or a draw may hold a record of the
  /// log.
  bool wipeIfPending(const std::function<void()>& onBusy = {});
  /// Makes room in the store when it needs it (a full log, the index, or a rebuild due), after a pending wipe (Open
  /// only: an Idle step leaves a wipe to the next Open, as it takes seconds, and does nothing else meanwhile): a
  /// reclaim of its oldest segment or a rebuild of its index, one step for Idle, until enough for Open, which calls
  /// `onBusy` first. Before that, room to make or not, it takes the store's use counts when a commit made them due
  /// (FlashGlyphStore::countsDue()): a commit runs inside a draw or a section build, where a session-long block could
  /// pin memory the reader released, so the counts wait for this call. Once writes resume the ring is freed and new
  /// glyphs are stored again. Only under RenderLock, and where no glyph record of the set is in use across the call: a
  /// rebuild with a full journal wipes the store instead. True when it did work (a reclaim, a rebuild or a wipe); false
  /// when the store is not open, the lock is not held, or there was nothing to do (taking the counts aside).
  bool makeRoom(FlashGlyphStore::Budget budget, const std::function<void()>& onBusy = {});
  /// The store reacts as if it had just filled up: new glyphs go to the ring, and the next makeRoom() reclaims. The
  /// serial test API's CMD:TTF:FULL, to reach what a full store does at any size. False when no store is open.
  bool markFull();
  /// Whether an Idle step would do something now: the store is open, no wipe is pending (an Idle step leaves it to the
  /// next Open), and its use counts are due or it has room to make in idle time. The serial test API's CMD:IDLE reads
  /// it. Only under RenderLock.
  bool needsIdleRoom() const;
  /// Whether makeRoom(Budget::Open) would have work to do, seconds of it for a wipe: a caller that is not to be held up
  /// leaves the build that begins with it for later. Only under RenderLock.
  bool needsOpenRoom() const;

  /// What the set and its store hold now, for the serial test API's CMD:TTF.
  struct Stats {
    uint8_t families = 0;
    bool readsCard = false;  ///< a family reads its outlines from the card (SD mode)
    bool ringMode = false;
    bool wipePending = false;
    uint32_t logUsed = 0;
    uint32_t logSize = 0;
    uint32_t usedSlots = 0;     ///< glyph index slots in use
    uint32_t renders = 0;       ///< glyphs drawn from outlines since load, every family's
    uint32_t hits = 0;          ///< lookups the store answered since load
    uint16_t segments = 0;      ///< the log's segments
    uint16_t freeSegments = 0;  ///< of them, not live
    uint32_t liveSlots = 0;     ///< index slots that name a live record
    uint32_t drawsCounted = 0;  ///< draws the store counted as uses
  };
  Stats stats() const;

  /// How often a store filled up, was wiped and made room since boot, every set's, and how long the last wipe, the
  /// last room and the last install took (0 without the nowMs hook). Read from any task: the serial test API polls it
  /// for its EVT: lines.
  struct StoreEvents {
    uint32_t fills = 0;
    uint32_t wipes = 0;
    uint32_t lastWipeMs = 0;
    uint32_t rooms = 0;     ///< makeRoom() calls that did work
    uint32_t rebuilds = 0;  ///< index rebuilds they ran
    uint32_t dropped = 0;   ///< glyphs their reclaims dropped
    uint32_t lastRoomMs = 0;
    uint32_t lastInstallMs = 0;  ///< the last install's, from its plan to its header
  };
  static StoreEvents storeEvents();
  /// New glyphs are drawn without being stored until room is made (or the next wipe).
  bool ringMode() const { return ringMode_; }
  /// The heap the ring's bitmaps hold.
  uint32_t ringBytes() const;
  /// The one scratch block every family renders in, made or not.
  uint32_t scratchBytes() const { return rasterizer_.scratchBytes(); }
  /// SD mode: the 512-byte pages read from the card since load(), every family's.
  uint32_t sdPageReads() const { return sdPageReads_ + (sdPages_ ? sdPages_->misses() : 0); }
  /// A family reads its outlines from the card (SD mode).
  bool readsCard() const { return readsCard_; }

  /// Frees what the misses made on the heap: the scratch block (its plan kept), SD mode's page cache and the ring.
  /// Glyphs in the store need none of it, and the next miss makes it again. Only where no glyph record of the set is
  /// in use: as RenderLock is given back, and for the reader's memory ladder before an image decode. The bytes freed.
  uint32_t releaseMissMemory();
  /// Gives back the mapping of the style used last (FlashGlyphStore::unmapStyle()), whose record lies on the heap: the
  /// next use of a font file maps it again. Nothing holds a pointer into it between two uses, as another style's use
  /// moves it as well. False when none is mapped. Only under RenderLock.
  bool releaseStyleMapping();
  /// What releaseMissMemory() would free now.
  uint32_t missMemoryBytes() const;

  /// Frees every family's shaping faces (TtfFont::shapingFace). A section build's end calls it, after its plans, which
  /// read the faces' tables.
  void releaseShapingFaces();

 private:
  friend class TtfFont;
  friend struct TtfFontTestAccess;  // host tests: what an older firmware left in the store
  class MissScope;

  struct Pending {
    uint32_t codepoint;
    uint16_t glyph;
  };

  TtfFont::StylesResult openStyles(const Files* families, uint8_t count, ttf::ScratchPlan* plan);
  bool install(const Files* families, uint8_t count, const uint8_t* identity, const std::function<void()>& onBusy);
  // Whether the open store's log leaves `reserved` pages beside it as a plan made now, from `freeMapPages` (measured
  // with nothing of the store mapped) and its own styles, would.
  bool leavesReservedPages(uint32_t freeMapPages, uint32_t reserved) const;
  const EpdGlyph* drawToRing(const EpdGlyph& metrics);
  void freeRingSlot(uint8_t slot);
  void freeRing();
  bool ownsBitmap(const EpdGlyph* glyph, const uint8_t*& bitmap) const;
  void failed(uint8_t style, uint32_t codepoint, ttf::Status status, bool haveKey, uint32_t key);
  // The stem fitter's reference values for `script`'s glyphs of `face` at `ppem26_6`, emboldened or not and at a Font
  // Weight step: from fits_, else measured on its 'o' or the script's characters (TtfFont.cpp). Loads them into the
  // scratch block: call before loading the glyph.
  ttf::Status fitReferences(FontBytes& bytes, const ttf::Face& face, uint32_t ppem26_6, bool bold, uint8_t weight,
                            ttf::FitScript script, ttf::StemFitReferences* references);
  void noteCommit(FlashGlyphStore::Commit result);
  void noteWiped(uint32_t startMs);
  uint32_t batchCapacity() const { return rasterizer_.plan().outputBytes; }
  bool beginMiss();
  void endMiss();
  bool heapPages();
  void usePages(ttf::SdPageCache* pages);
  void noMemory(uint32_t codepoint);

  NorFlash& flash_;
  FlashGlyphStore store_;
  ttf::Rasterizer rasterizer_;
  // The stem fitter's reference values (TtfStemFit.h) of the faces, sizes, weights and scripts drawn last, each
  // measured once (fitReferences()); a newcomer takes the oldest entry. A body's four styles, a heading size and an
  // accent family fit together.
  struct FitEntry {
    uint32_t face = 0;  // the face's stamp; 0: empty
    uint16_t ppem = 0;
    bool bold = false;
    uint8_t weight = 0;
    ttf::FitScript script = ttf::FitScript::Default;
    ttf::StemFitReferences references;
  };
  static constexpr uint8_t kFitEntries = 8;
  FitEntry fits_[kFitEntries];
  uint8_t nextFit_ = 0;
  // SD mode's page cache while a miss has one: ownedPages_, or a lookup's block of the lent arena.
  ttf::SdPageCache* sdPages_ = nullptr;
  std::unique_ptr<ttf::SdPageCache> ownedPages_;
  uint32_t sdPageReads_ = 0;        // the pages caches given back since load() read
  BuildArena* lentFrom_ = nullptr;  // the arena the lookup in progress draws in, if any
  BuildArena::Block lent_;
  std::unique_ptr<TtfFont> fonts_[kMaxFamilies];
  uint8_t count_ = 0;
  bool readsCard_ = false;
  bool failedForNow_ = false;  // failedForNow()
  // During a load: the store predates GDEF-aware kerning (glyphstore::kFlagGdefKerning) and a style's kerning depends
  // on GDEF, so the pairs it holds are not those the style kerns now.
  bool kerningPredatesGdef_ = false;
  // During a load: the store predates kerning by script (glyphstore::kFlagScriptKerning) and a style's kerning the
  // script tiers change, so the pairs it holds are not those the style kerns now.
  bool kerningPredatesScripts_ = false;
  bool missesStarved_ = false;  // the heap could not hold a miss's memory in this pass (beginMiss())
  bool ringMode_ = false;

  // The ring: glyphs drawn without being stored. Their records live until the slot is reused, 8 lookups later.
  EpdGlyph ringGlyphs_[kRingSlots] = {};
  std::unique_ptr<uint8_t[]> ringBitmaps_[kRingSlots];
  uint16_t ringCapacity_[kRingSlots] = {};
  uint8_t ringNext_ = 0;

  Pending pending_[kPrefetchGlyphs] = {};
  uint8_t failuresLogged_ = 0;
};
