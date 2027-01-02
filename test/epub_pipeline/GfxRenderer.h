#pragma once
// Host-test GfxRenderer stub for the full-pipeline harness (test/epub_pipeline).
//
// Unlike the minimal gif_decoder stub, this one implements the text-measurement
// API with DETERMINISTIC synthetic metrics so the real layout engine
// (Section/ParsedText/TextBlock/ChapterHtmlSlimParser) can run on the host and
// produce reproducible line breaks and word positions. The numbers do not match
// any real font; equivalence testing only requires that both sides of a
// comparison (two runs, or old-path vs new-path) use the same metrics.
//
// Metric model (all per codepoint, style-aware, kerning-free):
//   advance(cp)        = 6 + (cp % 7)            -> 6..12 px
//   advance(cp, BOLD)  = advance(cp) + 1
//   advance(cp), a full-width CJK character (Han, kana, Hangul, CJK punctuation, full-width forms) = 16 px, one em,
//   as a CJK font sets them
//   space width        = 6 px
//   line height        = 24 px, ascender = 18 px
// Scaled variants multiply and truncate toward zero, mirroring the integer
// snapping the device renderer applies.
#include <Arduino.h>
#include <EpdFontFamily.h>
#include <GlyphProvider.h>
#include <GlyphRun.h>
#include <TextScale.h>
#include <Utf8.h>

#include <cmath>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include "Epub/CjkPunctuation.h"
#include "StubLetterSpacing.h"

class ShapingFace;

enum Color : uint8_t { Clear = 0x00, White = 0x01, LightGray = 0x05, DarkGray = 0x0A, Black = 0x10 };

// Where a glyph's ink sits in its advance (the real renderer's GlyphInk).
struct GlyphInk {
  int left = 0;
  int width = 0;
  int top = 0;
  int height = 0;
  int advance = 0;
};

class GfxRenderer {
 public:
  enum RenderMode { BW, GRAYSCALE_LSB, GRAYSCALE_MSB };
  // Measuring this codepoint stands in for a TrueType glyph the heap had no room to draw (glyph_miss). 0: none.
  static inline uint32_t starvedCodepoint = 0;
  enum Orientation { Portrait, LandscapeClockwise, PortraitInverted, LandscapeCounterClockwise };

  static constexpr int VIEWABLE_MARGIN_TOP = 9;
  static constexpr int VIEWABLE_MARGIN_RIGHT = 3;
  static constexpr int VIEWABLE_MARGIN_BOTTOM = 3;
  static constexpr int VIEWABLE_MARGIN_LEFT = 3;

  // --- Screen / framebuffer surface (converters, DirectPixelWriter) ---
  void setOrientation(const Orientation o) {
    held_ = o;
    live_ = o;
  }
  void setDrawOrientation(const Orientation o) const { live_ = o; }
  Orientation getHeldOrientation() const { return held_; }
  static int screenWidthIn(const Orientation o) { return o == Portrait || o == PortraitInverted ? 480 : 800; }
  static int screenHeightIn(const Orientation o) { return o == Portrait || o == PortraitInverted ? 800 : 480; }
  int getScreenWidth() const { return screenWidthIn(live_); }
  int getScreenHeight() const { return screenHeightIn(live_); }
  int getScreenWidth(const Orientation o) const { return screenWidthIn(o); }
  int getDisplayWidth() const { return 480; }
  int getDisplayHeight() const { return 800; }
  uint16_t getDisplayWidthBytes() const { return 60; }
  Orientation getOrientation() const { return live_; }
  // The pass a test draws in, BW unless it says otherwise, as every build and dump runs: one renderer's own mode
  // (setRenderMode, as the reader's AA passes set it), else the mode every renderer of a test draws in
  // (renderModeForTest).
  inline static RenderMode renderModeForTest = BW;
  RenderMode getRenderMode() const { return renderMode_ != BW ? renderMode_ : renderModeForTest; }
  void setRenderMode(const RenderMode mode) const { renderMode_ = mode; }
  uint8_t* getWriteTarget() const { return frameBuffer_; }
  int getWriteOriginY() const { return 0; }
  int getWriteRows() const { return cacheOnlyImageWrites_ ? 0 : 800; }
  // As the device's: while one is live the raw pixel writers see a zero-row window, and they nest.
  mutable bool cacheOnlyImageWrites_ = false;
  struct ScopedCacheOnlyImageWrites {
    explicit ScopedCacheOnlyImageWrites(const GfxRenderer& r) : renderer_(r), was_(r.cacheOnlyImageWrites_) {
      renderer_.cacheOnlyImageWrites_ = true;
    }
    ~ScopedCacheOnlyImageWrites() { renderer_.cacheOnlyImageWrites_ = was_; }
    ScopedCacheOnlyImageWrites(const ScopedCacheOnlyImageWrites&) = delete;
    ScopedCacheOnlyImageWrites& operator=(const ScopedCacheOnlyImageWrites&) = delete;

   private:
    const GfxRenderer& renderer_;
    const bool was_;
  };
  bool keepsImagePolarity() const { return false; }  // light mode: the harness has no inverted output
  void clearScreen(uint8_t = 0xFF) const {}

  // --- Drawing (no-ops: the harness never inspects pixels) ---
  // Test seam: every fillRect (color -1) and fillRectDither (its Color, -2 when it keeps ink), so a test can see what a
  // page element draws. Null: nothing.
  inline static void (*onFill)(int x, int y, int w, int h, int color) = nullptr;
  void drawPixel(int, int, bool = true) const {}
  // Test seam: the rows of pixels a table's horizontal lines take, top first; its box's two are not among them.
  mutable std::vector<int>* ruleDraws = nullptr;
  void drawLine(int, int, int, int, bool = true) const {}
  void drawLine(int, const int y1, int, const int y2, const int width, bool) const {
    if (ruleDraws != nullptr && y1 == y2) {
      for (int i = 0; i < width; ++i) ruleDraws->push_back(y1 + i);
    }
  }
  void drawRect(int, int, int, int, bool = true) const {}
  void drawRect(const int x, const int y, const int w, const int h, int, bool) const {
    ++rectsDrawn;
    if (onFrame != nullptr) onFrame(x, y, w, h);
  }
  // Test seam: each bordered drawRect's box (a placeholder frame). Null: nothing.
  inline static void (*onFrame)(int x, int y, int w, int h) = nullptr;
  // Test seam: the bordered drawRect calls so far (a placeholder frame).
  mutable int rectsDrawn = 0;
  // Test seam: each drawRoundedRect (the frame around inline code). Null: nothing.
  inline static void (*onRoundedRect)(int x, int y, int w, int h, int lineWidth, int radius) = nullptr;
  void drawRoundedRect(const int x, const int y, const int w, const int h, const int lineWidth, const int radius,
                       bool) const {
    if (onRoundedRect != nullptr) onRoundedRect(x, y, w, h, lineWidth, radius);
  }
  void fillRect(const int x, const int y, const int w, const int h, bool = true) const {
    if (onFill != nullptr) onFill(x, y, w, h, -1);
  }
  void fillRectDither(const int x, const int y, const int w, const int h, const Color color,
                      const bool keepInk = false) const {
    if (onFill != nullptr) onFill(x, y, w, h, keepInk ? -2 : static_cast<int>(color));
  }

  // --- Font lifecycle (built-in-font behavior: everything is always ready) ---
  bool isFontCacheScanning() const { return false; }
  // Test seam: the letters made ready, and those measured before they were, each of which a card font loads from the
  // card one at a time. Null: not looked at.
  struct Letters {
    std::set<uint32_t> ready;
    std::set<uint32_t> unready;
  };
  inline static Letters* letters = nullptr;
  // The most bytes ensureFontReady() was handed at once, for a test to reset and read.
  inline static size_t longestReadyText = 0;
  void ensureFontReady(int, const char* text) const {
    longestReadyText = std::max(longestReadyText, strlen(text));
    if (letters == nullptr) return;
    for (const uint8_t* p = reinterpret_cast<const uint8_t*>(text); *p;) {
      uint32_t cp;
      p = decodeUtf8(p, cp);
      letters->ready.insert(cp);
    }
  }
  static void noteMeasured(const uint32_t cp) {
    if (letters != nullptr && letters->ready.count(cp) == 0) letters->unready.insert(cp);
  }
  void clearFontAccumulation() const {}

  // --- Deterministic text metrics ---
  int getTextWidth(int fontId, const char* text, EpdFontFamily::Style style = EpdFontFamily::REGULAR) const {
    return getTextAdvanceX(fontId, text, style);
  }
  int getTextWidthScaled(int fontId, const char* text, EpdFontFamily::Style style, TextScale scale) const {
    return scale.applyTruncated(getTextWidth(fontId, text, style));
  }
  // Test seam: called on every measurement, so a test can look at state the layout holds mid-build. Null: nothing.
  inline static void (*onTextAdvance)() = nullptr;
  int32_t letterSpacingFP(int /*fontId*/, const int hundredths) const {
    return stub_letter_spacing::fp(fontAscender, hundredths);
  }
  int getTextAdvanceX(int /*fontId*/, const char* text, EpdFontFamily::Style style, const int32_t spacingFP = 0) const {
    if (onTextAdvance != nullptr) onTextAdvance();
    int w = 0;
    for (const uint8_t* p = reinterpret_cast<const uint8_t*>(text); *p;) {
      uint32_t cp;
      p = decodeUtf8(p, cp);
      if (cp == starvedCodepoint) glyph_miss::noteStarved();
      noteMeasured(cp);
      w += advance(cp, style);
    }
    return w + stub_letter_spacing::width(text, spacingFP);
  }
  // The stub font has every glyph, CJK included, but those a test takes from it (null: none).
  inline static bool (*lacks)(int fontId, uint32_t cp) = nullptr;
  inline static bool partialItalic = false;
  bool hasNativeItalic(int, EpdFontFamily::Style) const { return partialItalic; }
  bool hasGlyph(const int fontId, const uint32_t cp, const EpdFontFamily::Style style) const {
    if (partialItalic && (style & EpdFontFamily::ITALIC) && cp == U'臺') return false;
    return lacks == nullptr || !lacks(fontId, cp);
  }
  // Where a glyph's ink sits in its advance, as a CJK font draws its marks: an opening bracket on the right half,
  // a closing bracket, 。 and 、 on the left half, the other marks centred; anything else fills its advance.
  bool getGlyphInk(const int /*fontId*/, const uint32_t cp, const EpdFontFamily::Style style, GlyphInk& ink) const {
    const int adv = advance(cp, style);
    const CjkPunctuation::Class cls = CjkPunctuation::classOf(cp);
    switch (cls) {
      case CjkPunctuation::Class::None:
        ink.left = 0;
        ink.width = adv;
        break;
      case CjkPunctuation::Class::Opening:
        ink.left = (adv + 1) / 2;
        ink.width = adv - ink.left;
        break;
      case CjkPunctuation::Class::Closing:
      case CjkPunctuation::Class::FullStop:
      case CjkPunctuation::Class::Comma:
        ink.left = 0;
        ink.width = adv / 2;
        break;
      default:
        ink.left = adv / 4;
        ink.width = adv / 2;
        break;
    }
    // Vertically: 、 and 。 sit on the baseline in the lower part of the cell, as a real one does; the rest fill
    // the whole em box.
    if (cls == CjkPunctuation::Class::Comma || cls == CjkPunctuation::Class::FullStop) {
      ink.top = ink.height = (adv * 3 + 5) / 10;
    } else {
      ink.top = (adv * 88 + 50) / 100;
      ink.height = adv;
    }
    ink.advance = adv;
    return true;
  }
  int getSpaceWidth(int, EpdFontFamily::Style = EpdFontFamily::REGULAR) const {
    noteMeasured(' ');
    return 6;
  }
  int getSpaceAdvance(int, uint32_t, uint32_t, EpdFontFamily::Style) const { return 6; }
  // getSpaceAdvance()'s parts, as ParsedText's layout pass asks for them (4.4 fixed point): they sum to it.
  int32_t spaceGlyphAdvanceFP(const int fontId, const EpdFontFamily::Style style) const {
    return static_cast<int32_t>(getSpaceAdvance(fontId, 0, 0, style)) << 4;
  }
  int32_t kerningFP(int /*fontId*/, uint32_t /*leftCp*/, uint32_t /*rightCp*/, EpdFontFamily::Style /*style*/) const {
    return 0;
  }
  int snapSpaceAdvance(int /*fontId*/, const int32_t totalFP) const { return (totalFP + 8) >> 4; }
  int getKerning(int, uint32_t, uint32_t, EpdFontFamily::Style) const { return 0; }
  int getLineHeight(int) const { return 24; }
  int getLineHeightScaled(int, TextScale scale) const { return scale.applyTruncated(24); }
  // Test seam for the image-header heap recovery. 0 (the default) models a host build with
  // no cache manager at all, so callers are told nothing was released. When set, this models
  // the real thing — dropping the SD-font glyph caches frees heap — by reporting success and
  // raising the simulated free heap to that figure.
  uint32_t heapAfterFontCacheRelease = 0;
  bool releaseFontCaches() {
    if (heapAfterFontCacheRelease == 0) return false;
    ESP.setFreeHeap(heapAfterFontCacheRelease);
    return true;
  }
  // Test seam: the ascender of every font. 18 is more than a full-width character (16); many CJK fonts have less.
  static inline int fontAscender = 18;
  int getFontAscenderSize(int) const { return fontAscender; }
  int getFontAscenderSizeScaled(int, TextScale scale) const { return scale.applyTruncated(fontAscender); }
  int getTextHeight(int) const { return 24; }
  // Synthetic ink model: caps span 14 px above the baseline, nothing below
  // (matches the deterministic-metrics philosophy above; 18-14=4 px leading).
  bool getTextInkMetrics(int, const char* text, EpdFontFamily::Style, int* aboveBaseline, int* belowBaseline) const {
    *aboveBaseline = 0;
    *belowBaseline = 0;
    if (text == nullptr || *text == '\0') return false;
    *aboveBaseline = 14;
    return true;
  }

  // --- Text drawing (no-ops) ---
  // A test that sets `textDraws` gets each text draw: the frame it was drawn in and where.
  struct TextDraw {
    std::string text;
    Orientation frame;
    int x;
    int y;
    TextScale scale;
    int32_t spacingFP = 0;
  };
  mutable std::vector<TextDraw>* textDraws = nullptr;
  // The page's words come formed (drawFormedText); this stub records both entry points alike.
  void drawFormedText(int, int x, int y, const char* text, bool = true, EpdFontFamily::Style = EpdFontFamily::REGULAR,
                      const int32_t spacingFP = 0) const {
    if (textDraws) textDraws->push_back({text, live_, x, y, TextScale(), spacingFP});
  }
  void drawFormedTextScaled(int, int x, int y, const char* text, bool, EpdFontFamily::Style, TextScale scale,
                            const int32_t spacingFP = 0) const {
    if (textDraws) textDraws->push_back({text, live_, x, y, scale, spacingFP});
  }
  void drawText(int f, int x, int y, const char* text, bool black = true,
                EpdFontFamily::Style style = EpdFontFamily::REGULAR) const {
    drawFormedText(f, x, y, text, black, style);
  }
  void drawTextScaled(int f, int x, int y, const char* text, bool black, EpdFontFamily::Style style,
                      TextScale scale) const {
    drawFormedTextScaled(f, x, y, text, black, style, scale);
  }
  // A shaped run, measured as the real renderer's glyphRunWidth measures it (the records' pen, accumulated outside
  // drawTextScaled's unscaled window; this stub's fonts have a base scale of 1). A test that sets `glyphRunDraws` gets
  // each run draw.
  struct GlyphRunDraw {
    int fontId;
    int x;
    int y;
    uint16_t count;
    TextScale scale;
  };
  mutable std::vector<GlyphRunDraw>* glyphRunDraws = nullptr;
  void drawGlyphRun(const int fontId, const int x, const int y, const GlyphRun& run, bool = true,
                    EpdFontFamily::Style = EpdFontFamily::REGULAR, const TextScale scale = TextScale()) const {
    if (glyphRunDraws) glyphRunDraws->push_back({fontId, x, y, run.count, scale});
  }
  int glyphRunWidth(int, const GlyphRun& run, const TextScale scale = TextScale()) const {
    return glyphRunAdvance(run, scale < TextScale::percent(99) || scale > TextScale::percent(101));
  }
  // The face a shaper reads for a font's style, and its ppem (26.6), as the real renderer's shapingFace answers: a
  // test's seam decides, a face refused its memory included; null (the default) is a font that cannot shape, as the
  // stub's synthetic fonts are.
  static inline ShapingFace* (*shapingFaceSource)(int fontId, EpdFontFamily::Style style, uint32_t* ppem26_6,
                                                  bool* refused) = nullptr;
  ShapingFace* shapingFace(const int fontId, const EpdFontFamily::Style style, uint32_t* ppem26_6,
                           bool* refused = nullptr) const {
    return shapingFaceSource != nullptr ? shapingFaceSource(fontId, style, ppem26_6, refused) : nullptr;
  }
  // A section build's end frees the shaping faces: counted, so a test sees each build do it.
  static inline int shapingReleases = 0;
  static void releaseShapingFaces() { ++shapingReleases; }
  TextScale fontBaseScale(int) const { return TextScale(); }
  // The glyph-ID prefetch of a build's warm step: counted per run / batch.
  mutable int prefetchedRuns = 0;
  void prefetchGlyphs(int, const uint16_t*, size_t, EpdFontFamily::Style) const {}
  void prefetchGlyphRun(int, const GlyphRun&, EpdFontFamily::Style) const { ++prefetchedRuns; }
  void drawCenteredText(int, int, const char*, bool = true, EpdFontFamily::Style = EpdFontFamily::REGULAR) const {}
  void drawTextRotated90CW(int, int, int, const char*, bool = true,
                           EpdFontFamily::Style = EpdFontFamily::REGULAR) const {}

 private:
  static int advance(const uint32_t cp, const EpdFontFamily::Style style) {
    const bool fullWidthCjk = utf8IsCjkBreakable(cp) && !(cp >= 0xFF61 && cp <= 0xFFDC);  // halfwidth forms are narrow
    const int base = fullWidthCjk ? 16 : 6 + static_cast<int>(cp % 7);
    // Style is a bitmask; only the BOLD bit affects width in this synthetic model.
    return (style & EpdFontFamily::BOLD) ? base + 1 : base;
  }
  // Minimal UTF-8 decode; invalid bytes consume one byte and yield U+FFFD so
  // malformed input still measures deterministically.
  static const uint8_t* decodeUtf8(const uint8_t* p, uint32_t& cp) {
    if (*p < 0x80) {
      cp = *p;
      return p + 1;
    }
    if ((*p & 0xE0) == 0xC0 && (p[1] & 0xC0) == 0x80) {
      cp = ((*p & 0x1Fu) << 6) | (p[1] & 0x3Fu);
      return p + 2;
    }
    if ((*p & 0xF0) == 0xE0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80) {
      cp = ((*p & 0x0Fu) << 12) | ((p[1] & 0x3Fu) << 6) | (p[2] & 0x3Fu);
      return p + 3;
    }
    if ((*p & 0xF8) == 0xF0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80 && (p[3] & 0xC0) == 0x80) {
      cp = ((*p & 0x07u) << 18) | ((p[1] & 0x3Fu) << 12) | ((p[2] & 0x3Fu) << 6) | (p[3] & 0x3Fu);
      return p + 4;
    }
    cp = 0xFFFD;
    return p + 1;
  }

  Orientation held_ = Portrait;
  mutable Orientation live_ = Portrait;
  mutable RenderMode renderMode_ = BW;

  // Converters write decoded pixels through getWriteTarget(); give them a real
  // buffer so those paths are memory-safe if exercised.
  mutable uint8_t frameBufferStorage_[60 * 800] = {};
  uint8_t* const frameBuffer_ = frameBufferStorage_;
};
