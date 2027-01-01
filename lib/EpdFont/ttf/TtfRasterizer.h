#pragma once

#include <cstdint>
#include <memory>

#include "EpdFontData.h"
#include "FontBytes.h"
#include "TtfFace.h"
#include "TtfPackedOutline.h"
#include "TtfStemFit.h"

struct TTF_Grays_Walk_;  // ftgrays.h's walk over an outline

namespace ttf {

class MeasureSink;  // TtfOutlineStream.h, as all of these
struct OutlineSource;
class PointSink;
struct StreamState;
enum class Orientation : uint8_t;  // TtfEmbolden.h

/// What became of a glyph (spec 6.1).
enum class Status : uint8_t {
  Ok,           ///< loaded or drawn; a glyph with no outline (a space) loads with width and height 0
  Unsupported,  ///< permanent: a point-matched or scaled-offset component, more than 65,535 points (FreeType's
                ///< own count is 16 bits), too deep or too many components, a CFF charstring using `random` or
                ///< past the interpreter's operator budget, a CFF size scale past 32 bits once multiplied by
                ///< the font DICT's units-per-em ratio, a bitmap over 255 px a side or over the output region,
                ///< or coordinates out of range (past kMaxCoord, or a CFF point past 32 bits in font units once
                ///< the font matrix and offset are applied)
  Malformed,    ///< permanent: broken glyph data (a read past the glyph or the file, contour ends out of
                ///< order, a flag run past the last point, a glyph index past numGlyphs)
  Transient,    ///< nothing is known to be wrong with the glyph (an SD read failed, Stage 2c; no scratch block;
                ///< or a size larger than the block was planned for): not marked in the store, tried again
};

constexpr bool isPermanent(const Status status) { return status == Status::Unsupported || status == Status::Malformed; }
const char* statusName(Status status);

/// Hashed into the glyph store's identity (setIdentity()) beside kStemFitVersion: bump when the engine draws a glyph it
/// refused before, so the marks installed stores keep of refused glyphs go. 1: outlines of any size.
constexpr uint8_t kOutlineVersion = 1;
constexpr uint32_t kMaxOutputBytes = 4096;  ///< the 2-bit output region
/// The work region: the outline's records and, in what they leave, ftgrays' cells, which also take what the output
/// region has free. An outline with more points than it holds beside the fewest cells ftgrays takes is streamed.
/// On the C3s it is the smallest that draws everyday glyphs in one band, since a glyph that misses asks their heap for
/// the block in one piece: 1,024 points held; 4 KB draw dense Chinese glyphs in two bands at 14 pt and cost a fifth
/// more, 8 KB gain nothing there.
constexpr uint32_t kWorkBytesSmall = 6144;
/// The boards with PSRAM, where malloc puts a block this size: 3,584 points held. Brush faces (Fredericka the Great)
/// then stream nothing and take half the time, glyphs of 26 pt and over 512 points one band
/// (docs/design/large-outlines.md).
constexpr uint32_t kWorkBytesPsram = 16384;
// The macro HalCapabilities::keepsSecondaryBuffer() reads: HalCapabilities needs the device's BoardConfig, which the
// host tests and the bench do not have.
#if defined(BOARD_HAS_PSRAM) && BOARD_HAS_PSRAM
constexpr uint32_t kWorkBytes = kWorkBytesPsram;
#else
constexpr uint32_t kWorkBytes = kWorkBytesSmall;
#endif
constexpr uint32_t kMaxPpem26_6 = 255 << 6;  ///< larger sizes cannot fit EpdGlyph's 8-bit width and height
/// Outline coordinates (26.6) past this either way are Unsupported: far past any glyph that fits, and every product
/// stays in range.
constexpr int64_t kMaxCoord = 1 << 24;

/// The parts of the scratch block (spec 5.3).
struct ScratchPlan {
  uint32_t outputBytes = 0;
  /// The largest size the output region was sized for. A glyph too big for the region at a larger size is
  /// the plan's fault, not the glyph's, so it reports Transient rather than Unsupported.
  uint32_t maxPpem26_6 = kMaxPpem26_6;
  uint32_t workBytes = kWorkBytes;
  /// The most points held, whatever the work region has room for: with 0 every glyph is streamed (the host tests).
  uint16_t heldPoints = UINT16_MAX;
};

/// The plan for one face: the output from head's box at `maxPpem26_6` (the largest size the family renders), but never
/// less than the em square, since head's box can lie; capped. A bitmap past the output's cap at a planned size reports
/// Unsupported. `emboldened`: with room for synthetic bold's growth too, twice its strength each way (a sharp corner
/// reaches past the strength). `slanted`: with room for synthetic italic's shear too, the planned height times kSlant,
/// across. `fitted`: with room for the stem fitter's moves too (TtfStemFit.h), two pixels each way. `weight`: with room
/// for that Font Weight step's growth too, as for synthetic bold's.
ScratchPlan planScratch(const Face& face, uint32_t maxPpem26_6, bool emboldened = false, bool slanted = false,
                        bool fitted = false, uint8_t weight = 0);
/// The larger of each part, so one block serves every style of a family.
ScratchPlan mergePlans(const ScratchPlan& a, const ScratchPlan& b);

/// How much a glyph grows (spec 7.2; docs/design/font-weight.md): the outline's growth on each axis, 26.6 pixels. Never
/// negative: drawnStrength() never returns one, and embolden() does not check.
struct Strength {
  int32_t x = 0;
  int32_t y = 0;
  /// The part of `x` that the advance does not grow by: the outline takes half of it to each side, so a glyph whose
  /// place is given (a Chinese character's em, a shaped run's advances) stays in the middle of it. At most `x`.
  int32_t kept = 0;

  bool any() const { return x != 0 || y != 0; }
};
/// Synthetic bold's strength at `ppem26_6`.
Strength emboldenStrength(uint32_t ppem26_6);
/// The Font Weight's heaviest step. A step is half a pixel at 64 px per em, on both axes, as KOReader's is.
constexpr uint8_t kMaxWeight = 3;
/// What a style grows by at Font Weight step `weight` (0: none), a synthetic bold one (`bold`) besides its own
/// strength. `keepsAdvance`: the weight's part is `kept`.
Strength drawnStrength(uint32_t ppem26_6, bool bold, uint8_t weight, bool keepsAdvance = false);
/// Synthetic italic's shear (spec 7.4), 16.16: FT_GlyphSlot_Oblique's, about 12 degrees.
constexpr int32_t kSlant = 0x366A;

/// Glyph outlines to 2-bit bitmaps: FreeType's TrueType loader rebuilt in integers (simple glyphs, compound
/// glyphs with offsets and 2.14 transforms, unhinted, exactly as FreeType scales them), and its CFF loader (the
/// charstring interpreter of TtfCffCharString, then cff_slot_load's font matrix and scale), feeding FreeType's own
/// anti-aliasing rasterizer (ftgrays), whose coverage spans are packed straight into the 2-bit stream with the
/// converter's thresholds. One per loaded set, drawing in the scratch block it makes or is lent.
///
/// Two steps, so a caller can learn a glyph's size before choosing where it goes: load() reads and scales
/// the outline into the scratch block and reports the metrics; rasterize() draws it anywhere.
///
/// An outline of any size. It is held in the block, four bytes a point (TtfPackedOutline.h), or, when it has more
/// points than the work region holds, not at all: load(), each step after it and each band of rasterize() then run the
/// font's data through once more, a point at a time, and apply the steps taken so far on the way (TtfOutlineStream.h).
/// The pixels are the same; each pass takes about as long as a load. Two things follow: `bytes` and `face` must stay as
/// they are until the glyph is rasterized (load() keeps pointers to them), and the steps come in the engine's order,
/// embolden(), fit(), slant(), each once at most, or report Unsupported.
///
/// Not reentrant across instances: ftgrays' standalone raster object is a static, so renders must not overlap.
/// The engine renders only under RenderLock.
class Rasterizer {
 public:
  Rasterizer() = default;
  Rasterizer(const Rasterizer&) = delete;
  Rasterizer& operator=(const Rasterizer&) = delete;

  /// Plans the scratch block without making it: scratchBytes() is its size from then on. False when a part is out of
  /// range (logged); the plan before stays.
  bool setPlan(const ScratchPlan& plan);
  /// Makes the planned block on the heap, held until release(). False on OOM.
  bool allocate();
  /// setPlan(), then allocate().
  bool allocate(const ScratchPlan& plan);
  /// Draws in `block` instead, until release(): scratchBytes() bytes, aligned to 8, which the caller owns.
  void attach(uint8_t* block);
  /// Gives the block up, freeing it when allocate() made it. The plan stays; until a block is made or attached
  /// again, load() reports Transient.
  void release();
  bool allocated() const { return block_ != nullptr; }
  /// The planned block's size, made or not.
  uint32_t scratchBytes() const { return blockBytes_; }
  const ScratchPlan& plan() const { return plan_; }
  /// The output region, plan().outputBytes long: render() leaves its bitmap here, and a caller may fill it from the
  /// start with one bitmap after another. The raster works in what lies behind the bitmap it draws (rasterize()).
  uint8_t* output() { return block_; }

  /// Loads `glyph` of `face` at `ppem26_6` into the scratch block and fills `metrics`: width, height, left
  /// and top of FreeType's unhinted bitmap, advanceX (12.4) as the .cpfont converter derives it, and
  /// dataLength; dataOffset is 0. The converter auto-hints its bitmaps, so only advances and line metrics
  /// match a .cpfont of the same font; the boxes and pixels match FreeType unhinted.
  Status load(FontBytes& bytes, const Face& face, uint16_t glyph, uint32_t ppem26_6, EpdGlyph* metrics);
  /// Synthetic bold (spec 7.2) and the Font Weight: emboldens the outline of the last load() exactly as FreeType's
  /// FT_Outline_EmboldenXY does with `strength`, then moves it left by half of strength.kept, and updates its `metrics`
  /// the way FT_GlyphSlot_AdjustWeight does: the bitmap box from the new outline, a non-zero advance strength.x wider,
  /// less strength.kept (12.4, rounded; zero stays zero). An outline FreeType cannot orient stays as it is, the advance
  /// growing all the same. After a failed load() it returns that status; a bitmap that no longer fits reports what
  /// load() would.
  Status embolden(const Strength& strength, EpdGlyph* metrics);
  /// Synthetic italic (spec 7.4): shears the outline of the last load() (and embolden()) exactly as FreeType's
  /// FT_GlyphSlot_Oblique does, each point's x gaining FT_MulFix(y, kSlant) measured from the glyph's origin, and boxes
  /// it again; the advance stays. After a failed load() or embolden() it returns that status; a bitmap that no longer
  /// fits reports what load() would.
  Status slant(EpdGlyph* metrics);
  /// Stem fitting (TtfStemFit.h): moves the outline of the last load() (and embolden()) so its straight strokes, and
  /// its baseline, x-height and cap-height edges, sit on the pixel grid, and boxes it again; the advance stays. `fitX`:
  /// the x axis too, which an italic face or a style that will be slanted leaves alone. A glyph the fitter does not
  /// read (no orientation, above kStemFitMaxPpem26_6, a coordinate past its range) stays as it is, and so does an axis
  /// it cannot fit. After a failed load() or embolden() it returns that status; a bitmap that no longer fits reports
  /// what load() would.
  Status fit(const StemFitReferences& references, bool fitX, EpdGlyph* metrics);
  /// The stem fitter's standard widths, and the x-height row from the top of 'o' (design 2.12), from the outline of
  /// the last load() (and embolden()), which is 'o': into `references`, which stemFitLines() made. After a failed
  /// load() it changes nothing. Transient when an SD read of a streamed 'o' failed: `references` are not to be kept.
  Status measureStemFit(StemFitReferences* references);
  /// A shaped script's references (design 2.13), measured on its own characters grown by `strength`: its standard
  /// widths and its top line. Shaped: the face's script (shapedScriptOf()) first. Loads each character, so the glyph
  /// to draw is loaded after it. A face with no rules for it gets references whose `fits` is false. Transient on an
  /// SD read that failed.
  Status measureScript(FontBytes& bytes, const Face& face, uint32_t ppem26_6, const Strength& strength,
                       FitScript script, StemFitReferences* references);
  /// Point `i` of the outline of the last load() (and what followed it) at the glyph's origin, 26.6. False past the
  /// last point, after a failed load() or for a streamed outline. The host tests compare fitted points with the
  /// reference through it.
  bool outlinePoint(uint16_t i, int32_t* x, int32_t* y) const;
  /// Whether the outline of the last load() is streamed: more points than the work region holds.
  bool streamed() const { return loaded_ == Status::Ok && streamed_; }
  /// Draws the glyph of the last load() into `dst`, writing all of its dataLength bytes (MSB-first, rows
  /// continuous, as .cpfont bitmaps). After a failed load() it writes nothing and returns that status. With `dst` in
  /// the output region the cells take the rest of the region behind it, so nothing there is kept; with `dst` outside
  /// the block they take all of it. The more room, the fewer bands a large glyph is drawn in, and the sooner.
  Status rasterize(uint8_t* dst);
  /// load(), then rasterize() into output().
  Status render(FontBytes& bytes, const Face& face, uint16_t glyph, uint32_t ppem26_6, EpdGlyph* metrics);

 private:
  struct Loader;

  // --- The outline (TtfOutlineStream.cpp): held as `held_`, or streamed ---

  StreamState& stream() const;
  /// The start of the work region: the CFF interpreter's state while an outline is loaded, the stem fitter's tables
  /// while it is fitted, cells in the end. No held outline reaches into its first kMinCellPoolBytes.
  uint8_t* work() const { return block_ + workOffset_; }
  /// load()'s: the outline into the records, and its box and orientation; what finds no room there is streamed.
  Status loadOutline(FontBytes& bytes, const Face& face, uint16_t glyph, int32_t scale);
  Status emboldenOutline(const Strength& strength);
  void emboldenHeld(const Strength& half);
  Status slantOutline();
  Status drawOutline(uint8_t* dst) const;
  /// ftgrays over what `walk` hands it, its cells in `pool`.
  Status runGrays(uint8_t* dst, uint8_t* pool, uint32_t poolBytes, TTF_Grays_Walk_& walk) const;
  /// The box and the orientation of the outline as its steps now leave it, by a pass over a streamed one, and from a
  /// pass that took them (`sink`).
  Status measure();
  Status measured(const MeasureSink& sink);
  /// One pass: the outline into `sink` as its steps leave it, at the glyph's origin or from its bitmap box's corner
  /// (`boxed`).
  Status replay(PointSink& sink, bool boxed) const;
  /// One pass over the font's data, unstepped, for the loader the outline's kind takes. `originX` is added to every x.
  /// `pp1x`: the phantom point whose move to the origin is load()'s shift.
  Status walkSource(const OutlineSource& source, int32_t originX, void* decoder, PointSink& sink, int32_t* pp1x) const;
  Status walkTrueType(const OutlineSource& source, int32_t originX, PointSink& sink,
                      int32_t* pp1x) const;  // TtfRasterizer.cpp
  /// TtfCffLoad.cpp: in a unit of its own, the CFF loader's locals and inlining choices stay out of the TrueType
  /// loader's frames, which recurses through compound glyphs on the render task's stack.
  Status walkCff(const OutlineSource& source, void* decoder, PointSink& sink) const;

  /// The bitmap box of the outline's control box, into `metrics`. Leaves loaded_ alone.
  Status placeBox(EpdGlyph* metrics);
  /// The bitmap box's corner, 26.6 from the glyph's origin.
  int32_t left26() const { return xMin_ & ~63; }
  int32_t bottom26() const { return yMin_ & ~63; }
  /// The segments on `axis` of the outline as it now is, into the fitter's table in the work region (design 2.3), at
  /// the glyph's origin or from the bitmap box's corner (`boxed`). False when there are more than it holds, or a pass
  /// over a streamed outline failed: loaded_ is that failure then.
  bool findSegmentsOf(int axis, bool boxed, uint8_t* count);
  /// The width of the strongest stem on `axis` of the outline of the last load(), 0 when it has none (design 2.12).
  int16_t measuredWidth(int axis);
  /// The top of that outline from the baseline: its highest flat top edge (`flat`) or its highest point (2.13). False
  /// when it has no flat top edge.
  bool measuredTop(bool flat, int32_t* top);

  CffSourceCache cffSources_;         // loadOutline's: the last CID-keyed glyph's FDSelect range and font DICT
  uint8_t* block_ = nullptr;          // owned_, or the caller's (attach())
  std::unique_ptr<uint8_t[]> owned_;  // what allocate() made
  uint32_t blockBytes_ = 0;
  ScratchPlan plan_;
  uint32_t workOffset_ = 0;
  uint32_t streamOffset_ = 0;
  // The last load(): its status, its outline and its bitmap box.
  Status loaded_ = Status::Malformed;
  bool streamed_ = false;
  bool empty_ = true;  // no outline: a space
  Orientation orientation_{};
  uint8_t width_ = 0;
  uint8_t height_ = 0;
  PackedOutline held_;
  int32_t xMin_ = 0;  // the control box at the glyph's origin, 26.6
  int32_t yMin_ = 0;
  int32_t xMax_ = 0;
  int32_t yMax_ = 0;
  uint32_t ppem_ = 0;
};

}  // namespace ttf
