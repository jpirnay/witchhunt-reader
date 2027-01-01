#pragma once

#include <cstdint>
#include <memory>

#include "EpdFontData.h"
#include "FontBytes.h"
#include "TtfFace.h"
#include "TtfStemFit.h"

struct FT_BBox_;     // ftimage.h's control box, which fit() hands placeBox()
struct FT_Outline_;  // ... its outline, and ftgrays.h's walk over one, which runGrays() draws
struct TTF_Grays_Walk_;

namespace ttf {

class PointSink;     // TtfOutlineStream.h
struct StreamState;  // ... and what a streamed outline keeps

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
                ///< or a size larger than the block was planned for, or CFF outlines in a block planned
                ///< without them): not marked in the store, tried again
};

constexpr bool isPermanent(const Status status) { return status == Status::Unsupported || status == Status::Malformed; }
const char* statusName(Status status);

/// What the scratch arrays hold at most, 9 B a point on the C3 and 2 B a contour. No limit of a glyph: a larger outline
/// is streamed (Rasterizer, "An outline of any size"). The arrays are the quick way for all but a few.
constexpr uint16_t kMaxScratchPoints = 512;
constexpr uint16_t kMaxScratchContours = 256;
/// Hashed into the glyph store's identity (setIdentity()) beside kStemFitVersion: bump when the engine draws a glyph it
/// refused before, so the marks installed stores keep of refused glyphs go. 1: outlines of any size.
constexpr uint8_t kOutlineVersion = 1;
constexpr uint32_t kMaxOutputBytes = 4096;   ///< the 2-bit output region
constexpr uint32_t kPoolBytesFlash = 4096;   ///< ftgrays' cell pool for a family in flash mode
constexpr uint32_t kPoolBytesSd = 8192;      ///< ... and in SD mode (CJK: about 37% faster than 4 KB)
constexpr uint32_t kMaxPpem26_6 = 255 << 6;  ///< larger sizes cannot fit EpdGlyph's 8-bit width and height
/// Outline coordinates (26.6) past this either way are Unsupported: far past any glyph that fits, and every product
/// stays in range.
constexpr int64_t kMaxCoord = 1 << 24;

/// The parts of the scratch block (spec 5.3).
struct ScratchPlan {
  uint16_t points = 0;
  uint16_t contours = 0;
  uint32_t outputBytes = 0;
  uint32_t poolBytes = 0;
  /// The largest size the output region was sized for. A glyph too big for the region at a larger size is
  /// the plan's fault, not the glyph's, so it reports Transient rather than Unsupported.
  uint32_t maxPpem26_6 = kMaxPpem26_6;
  /// kCffDecoderBytes when a face the block serves has CFF outlines (the interpreter's state, which lives in the cell
  /// pool and takes no scratch of its own); 0 otherwise.
  uint32_t decoderBytes = 0;
};

/// The plan for one face: points and contours from maxp, or for CFF outlines, which maxp does not count, the caps
/// and the interpreter's state; the output from head's box at `maxPpem26_6` (the largest size the family renders),
/// but never less than the em square, since head's box can lie; each capped. A bitmap past the output's cap at a
/// planned size reports Unsupported; an outline past the arrays, whatever maxp said, is streamed. `emboldened`: with
/// room for synthetic bold's growth too, twice its strength each way (a sharp corner reaches past the strength).
/// `slanted`: with room for synthetic italic's shear too, the planned height times kSlant, across. `fitted`: with room
/// for the stem fitter's moves too (TtfStemFit.h), two pixels each way.
ScratchPlan planScratch(const Face& face, uint32_t maxPpem26_6, uint32_t poolBytes, bool emboldened = false,
                        bool slanted = false, bool fitted = false);
/// The larger of each part, so one block serves every style of a family.
ScratchPlan mergePlans(const ScratchPlan& a, const ScratchPlan& b);

/// How much synthetic bold grows a glyph (spec 7.2): the outline's growth on each axis, 26.6 pixels. Never negative:
/// emboldenStrength() never returns one, and embolden() does not check.
struct Strength {
  int32_t x = 0;
  int32_t y = 0;
};
/// Synthetic bold's strength at `ppem26_6`.
Strength emboldenStrength(uint32_t ppem26_6);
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
/// An outline of any size: one the scratch arrays cannot hold is not held at all. load(), each step after it and each
/// band of rasterize() then run the font's data through once more, a point at a time, and apply the steps taken so far
/// on the way (TtfOutlineStream.h). The pixels are the same; the time is about that of a load per pass. Two things
/// follow: `bytes` and `face` must stay as they are until the glyph is rasterized (load() keeps pointers to them), and
/// the steps come in the engine's order, embolden(), fit(), slant(), each once at most, or report Unsupported.
///
/// An outline of any size: one the scratch arrays cannot hold is not held at all. load(), each step after it and each
/// band of rasterize() then run the font's data through once more, a point at a time, and apply the steps taken so far
/// on the way (TtfOutlineStream.h). The pixels are the same; each pass takes about as long as a load. Two things
/// follow: `bytes` and `face` must stay as they are until the glyph is rasterized (load() keeps pointers to them), and
/// the steps come in the engine's order, embolden(), fit(), slant(), each once at most, or report Unsupported.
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
  /// The output region, plan().outputBytes long: render() leaves its bitmap here.
  uint8_t* output() { return block_ ? block_ + outputOffset_ : nullptr; }

  /// Loads `glyph` of `face` at `ppem26_6` into the scratch block and fills `metrics`: width, height, left
  /// and top of FreeType's unhinted bitmap, advanceX (12.4) as the .cpfont converter derives it, and
  /// dataLength; dataOffset is 0. The converter auto-hints its bitmaps, so only advances and line metrics
  /// match a .cpfont of the same font; the boxes and pixels match FreeType unhinted.
  Status load(FontBytes& bytes, const Face& face, uint16_t glyph, uint32_t ppem26_6, EpdGlyph* metrics);
  /// Synthetic bold (spec 7.2): emboldens the outline of the last load() exactly as FreeType's FT_Outline_EmboldenXY
  /// does with `strength`, and updates its `metrics` the way FT_GlyphSlot_AdjustWeight does: the bitmap box from the
  /// new outline, a non-zero advance strength.x wider (12.4, rounded; zero stays zero). An outline FreeType cannot
  /// orient stays as it is, the advance growing all the same. After a failed load() it returns that status; a bitmap
  /// that no longer fits reports what load() would.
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
  /// A shaped script's references (design 2.13), measured on its own characters as `bold` draws them: its standard
  /// widths and its top line. Shaped: the face's script (shapedScriptOf()) first. Loads each character, so the glyph
  /// to draw is loaded after it. A face with no rules for it gets references whose `fits` is false. Transient on an
  /// SD read that failed.
  Status measureScript(FontBytes& bytes, const Face& face, uint32_t ppem26_6, bool bold, FitScript script,
                       StemFitReferences* references);
  /// Point `i` of the outline of the last load() (and what followed it) at the glyph's origin, 26.6. False past the
  /// last point, after a failed load() or for a streamed outline. The host tests compare fitted points with the
  /// reference through it.
  bool outlinePoint(uint16_t i, int32_t* x, int32_t* y) const;
  /// Whether the outline of the last load() is streamed: larger than the scratch arrays.
  bool streamed() const { return loaded_ == Status::Ok && streamed_; }
  /// Draws the glyph of the last load() into `dst`, writing all of its dataLength bytes (MSB-first, rows
  /// continuous, as .cpfont bitmaps). After a failed load() it writes nothing and returns that status.
  Status rasterize(uint8_t* dst);
  /// load(), then rasterize() into output().
  Status render(FontBytes& bytes, const Face& face, uint16_t glyph, uint32_t ppem26_6, EpdGlyph* metrics);

 private:
  struct Loader;

  /// load()'s CFF outlines, into the scratch arrays at `scale` (26.6 per font unit), setting the outline's size. In
  /// TtfCffLoad.cpp: in a unit of its own, the CFF loader's locals and inlining choices stay out of load()'s frame and
  /// the TrueType loader's, which recurses through compound glyphs on the render task's stack.
  /// `full`: Unsupported because the arrays are too small.
  Status loadCff(FontBytes& bytes, const Face& face, uint16_t glyph, int32_t scale, uint16_t* numPoints,
                 uint16_t* numContours, bool* full);

  // --- A streamed outline (TtfOutlineStream.cpp) ---

  StreamState& stream() const;
  /// load()'s, once the arrays proved too small: the outline's box and orientation from a first pass.
  Status beginStream(FontBytes& bytes, const Face& face, uint16_t glyph, int32_t scale);
  Status emboldenStream(const Strength& strength);
  Status slantStream();
  Status rasterizeStream(uint8_t* dst) const;
  Status measureStream(uint32_t* points, int32_t* pp1x);
  /// One pass: the outline into `sink` as its steps leave it, at the glyph's origin or from its bitmap box's corner
  /// (`boxed`).
  Status replay(PointSink& sink, bool boxed) const;
  /// One pass over the source, unstepped. `pp1x`: where the first pass leaves the phantom point of load()'s shift.
  Status walkSource(PointSink& sink, int32_t* pp1x) const;
  Status walkTrueType(PointSink& sink, int32_t* pp1x) const;  // TtfRasterizer.cpp, load()'s loader
  Status walkCff(PointSink& sink) const;                      // TtfCffLoad.cpp, as loadCff()
  /// ftgrays over `outline`, or over what `walk` hands it, in the first `poolBytes` of the block.
  Status runGrays(uint8_t* dst, const FT_Outline_& outline, uint32_t poolBytes, TTF_Grays_Walk_* walk) const;

  /// load()'s bitmap box from the outline as it now is: moves the points so the box starts at (0, 0), records the
  /// corner it moved them from, and fills the box part of `metrics`. Leaves loaded_ alone.
  Status placeBox(EpdGlyph* metrics);
  /// The same from the outline's control box, known already (fit() maps its ends with the points); null when the
  /// outline has no points.
  Status placeBox(EpdGlyph* metrics, const FT_BBox_* control);
  /// Moves the outline back from its bitmap box's corner to the glyph's origin, where load() had it and where
  /// FreeType's synthesis reads it.
  void unbox();
  /// The outline's orientation as it now is (FT_Outline_Get_Orientation): +1 TrueType's, -1 PostScript's, 0 none.
  /// For fit() and measureStemFit(), which live in TtfStemFit.cpp.
  int8_t orientationNow() const;
  /// The segments on `axis` of the outline as it now is, into the fitter's table in the cell pool (design 2.3). False
  /// when there are more than it holds, or a pass over a streamed outline failed: loaded_ is that failure then.
  bool findSegmentsOf(int axis, bool trueType, uint8_t* count);
  int32_t highestPoint() const;
  /// The width of the strongest stem on `axis` of the outline of the last load(), 0 when it has none (design 2.12).
  int16_t measuredWidth(int axis);
  /// The top of that outline from the baseline: its highest flat top edge (`flat`) or its highest point (2.13). False
  /// when it has no flat top edge.
  bool measuredTop(bool flat, int32_t* top);

  CffSourceCache cffSources_;         // loadCff's: the last CID-keyed glyph's FDSelect range and font DICT
  uint8_t* block_ = nullptr;          // owned_, or the caller's (attach())
  std::unique_ptr<uint8_t[]> owned_;  // what allocate() made
  uint32_t blockBytes_ = 0;
  ScratchPlan plan_;
  uint32_t pointsOffset_ = 0;
  uint32_t contoursOffset_ = 0;
  uint32_t tagsOffset_ = 0;
  uint32_t decoderOffset_ = 0;
  uint32_t streamOffset_ = 0;
  uint32_t outputOffset_ = 0;
  // The last load(): its status, outline size and bitmap box.
  Status loaded_ = Status::Malformed;
  bool streamed_ = false;  // not in the arrays: numPoints_ then says only whether it has an outline
  uint16_t numPoints_ = 0;
  uint16_t numContours_ = 0;
  uint16_t width_ = 0;
  uint16_t height_ = 0;
  // The last load()'s size and bitmap box, whose bottom-left corner the outline was moved to.
  int32_t left_ = 0;
  int32_t bottom_ = 0;
  uint32_t ppem_ = 0;
};

}  // namespace ttf
