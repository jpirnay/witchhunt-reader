#pragma once
// Host-test shim for GfxRenderer — resolves ahead of lib/GfxRenderer/GfxRenderer.h
// via include-path order (this directory is listed before lib/GfxRenderer, which is
// on the include path last, for GlyphRun.h only).
//
// Implements exactly the measurement/draw surface that ParsedText.cpp and
// TextBlock.cpp use, with deterministic fixed-width metrics:
//   - every codepoint advances GLYPH_W pixels (scaled by the per-word scale)
//   - space advance is SPACE_W, kerning is always 0
//   - ascender is ASCENDER, scaled variants multiply and round
// drawText/drawTextScaled calls are recorded so tests can assert baseline
// alignment and per-word scales; drawGlyphRun and drawLine calls likewise.
//   - shapingFace asks the test's seam (shapingFaceSource; null: no font shapes), every font's base scale is 1, and
//     prefetchGlyphRun counts its calls (prefetchedRuns)

#include <EpdFontFamily.h>
#include <GlyphRun.h>
#include <TextScale.h>

#include <cstdint>
#include <string>
#include <vector>

#include "StubLetterSpacing.h"

class ShapingFace;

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
  enum Orientation { Portrait, LandscapeClockwise, PortraitInverted, LandscapeCounterClockwise };
  void setOrientation(const Orientation o) {
    held = o;
    live = o;
  }
  void setDrawOrientation(const Orientation o) const { live = o; }
  Orientation getOrientation() const { return live; }
  Orientation getHeldOrientation() const { return held; }
  int getScreenWidth(const Orientation o) const { return o == Portrait || o == PortraitInverted ? 480 : 800; }

  static constexpr int GLYPH_W = 10;
  static constexpr int SPACE_W = 5;
  static constexpr int ASCENDER = 16;
  static constexpr int LINE_HEIGHT = 20;

  struct DrawCall {
    std::string text;
    int fontId;
    int x;
    int y;
    TextScale scale;
    EpdFontFamily::Style style;
    Orientation frame;  // the live orientation at the call
    int32_t spacingFP = 0;
  };
  mutable std::vector<DrawCall> drawCalls;

  struct RectCall {
    int x;
    int y;
    int w;
    int h;
    bool state;
  };
  mutable std::vector<RectCall> fillRectCalls;

  struct GlyphRunDraw {
    int fontId;
    int x;
    int y;
    uint16_t count;
    TextScale scale;
  };
  mutable std::vector<GlyphRunDraw> glyphRunDraws;

  struct LineCall {
    int x1;
    int y1;
    int x2;
    int y2;
    int width;
  };
  mutable std::vector<LineCall> drawLineCalls;

  static int countCodepoints(const char* text) {
    int count = 0;
    for (const auto* p = reinterpret_cast<const unsigned char*>(text); *p != 0; ++p) {
      if ((*p & 0xC0) != 0x80) ++count;  // count UTF-8 lead bytes
    }
    return count;
  }

  // --- Measurement surface used by ParsedText ---
  int getSpaceWidth(int /*fontId*/, EpdFontFamily::Style /*style*/ = EpdFontFamily::REGULAR) const { return SPACE_W; }
  int32_t letterSpacingFP(int /*fontId*/, const int hundredths) const {
    return stub_letter_spacing::fp(ASCENDER, hundredths);
  }
  int getTextAdvanceX(int /*fontId*/, const char* text, EpdFontFamily::Style /*style*/,
                      const int32_t spacingFP = 0) const {
    return countCodepoints(text) * GLYPH_W + stub_letter_spacing::width(text, spacingFP);
  }
  int getSpaceAdvance(int /*fontId*/, uint32_t /*leftCp*/, uint32_t /*rightCp*/, EpdFontFamily::Style /*style*/) const {
    return SPACE_W;
  }
  // getSpaceAdvance()'s parts, as ParsedText's layout pass asks for them (4.4 fixed point): they sum to it.
  int32_t spaceGlyphAdvanceFP(const int fontId, const EpdFontFamily::Style style) const {
    return static_cast<int32_t>(getSpaceAdvance(fontId, 0, 0, style)) << 4;
  }
  int32_t kerningFP(int /*fontId*/, uint32_t /*leftCp*/, uint32_t /*rightCp*/, EpdFontFamily::Style /*style*/) const {
    return 0;
  }
  int snapSpaceAdvance(int /*fontId*/, const int32_t totalFP) const { return (totalFP + 8) >> 4; }
  int getKerning(int /*fontId*/, uint32_t /*leftCp*/, uint32_t /*rightCp*/, EpdFontFamily::Style /*style*/) const {
    return 0;
  }
  int getFontAscenderSize(int /*fontId*/) const { return ASCENDER; }
  int getFontAscenderSizeScaled(int /*fontId*/, const TextScale scale) const { return scale.apply(ASCENDER); }
  int getLineHeight(int /*fontId*/) const { return LINE_HEIGHT; }
  int getLineHeightScaled(int /*fontId*/, const TextScale scale) const { return scale.apply(LINE_HEIGHT); }
  void ensureFontReady(int /*fontId*/, const char* /*utf8Text*/) const {}
  bool hasGlyph(int /*fontId*/, uint32_t /*cp*/, EpdFontFamily::Style /*style*/) const { return true; }
  // Every glyph fills its advance and the em box.
  bool getGlyphInk(int fontId, uint32_t /*cp*/, EpdFontFamily::Style style, GlyphInk& ink) const {
    ink.left = 0;
    ink.advance = ink.width = ink.height = getTextAdvanceX(fontId, "x", style);
    ink.top = (ink.advance * 88 + 50) / 100;
    return true;
  }

  // --- Render surface used by TextBlock ---
  bool isFontCacheScanning() const { return false; }
  int getTextWidth(int fontId, const char* text, EpdFontFamily::Style style = EpdFontFamily::REGULAR) const {
    return getTextAdvanceX(fontId, text, style);
  }
  int getTextWidthScaled(int fontId, const char* text, EpdFontFamily::Style style, const TextScale scale) const {
    return scale.apply(getTextAdvanceX(fontId, text, style));
  }
  // The page's words come formed (drawFormedText); this stub records both entry points alike.
  void drawFormedText(int fontId, int x, int y, const char* text, bool black = true,
                      EpdFontFamily::Style style = EpdFontFamily::REGULAR, const int32_t spacingFP = 0) const {
    (void)black;
    drawCalls.push_back({text, fontId, x, y, TextScale(), style, live, spacingFP});
  }
  void drawFormedTextScaled(int fontId, int x, int y, const char* text, bool black, EpdFontFamily::Style style,
                            const TextScale scale, const int32_t spacingFP = 0) const {
    (void)black;
    drawCalls.push_back({text, fontId, x, y, scale, style, live, spacingFP});
  }
  void drawText(int fontId, int x, int y, const char* text, bool black = true,
                EpdFontFamily::Style style = EpdFontFamily::REGULAR) const {
    drawFormedText(fontId, x, y, text, black, style);
  }
  void drawTextScaled(int fontId, int x, int y, const char* text, bool black, EpdFontFamily::Style style,
                      const TextScale scale) const {
    drawFormedTextScaled(fontId, x, y, text, black, style, scale);
  }
  // A shaped run: drawn as the real renderer's drawGlyphRun is called, measured as its glyphRunWidth measures (the
  // records' pen, accumulated outside drawTextScaled's unscaled window; this stub's fonts have a base scale of 1).
  void drawGlyphRun(const int fontId, const int x, const int y, const GlyphRun& run, bool /*black*/ = true,
                    EpdFontFamily::Style /*style*/ = EpdFontFamily::REGULAR,
                    const TextScale scale = TextScale()) const {
    glyphRunDraws.push_back({fontId, x, y, run.count, scale});
  }
  int glyphRunWidth(int /*fontId*/, const GlyphRun& run, const TextScale scale = TextScale()) const {
    return glyphRunAdvance(run, scale < TextScale::percent(99) || scale > TextScale::percent(101));
  }
  // The face a shaper reads for a font's style, and its ppem (26.6), as the real renderer's shapingFace answers: the
  // test's seam decides, a face refused its memory included; null (the default) is a font that cannot shape.
  static inline ShapingFace* (*shapingFaceSource)(int fontId, EpdFontFamily::Style style, uint32_t* ppem26_6,
                                                  bool* refused) = nullptr;
  ShapingFace* shapingFace(const int fontId, const EpdFontFamily::Style style, uint32_t* ppem26_6,
                           bool* refused = nullptr) const {
    return shapingFaceSource != nullptr ? shapingFaceSource(fontId, style, ppem26_6, refused) : nullptr;
  }
  TextScale fontBaseScale(int /*fontId*/) const { return TextScale(); }
  // The glyph-ID prefetch of a build's warm step: counted per run / batch.
  mutable int prefetchedRuns = 0;
  void prefetchGlyphs(int, const uint16_t*, size_t, EpdFontFamily::Style) const {}
  void prefetchGlyphRun(int /*fontId*/, const GlyphRun& /*run*/, EpdFontFamily::Style /*style*/) const {
    ++prefetchedRuns;
  }
  void drawLine(const int x1, const int y1, const int x2, const int y2, const int lineWidth, bool /*state*/) const {
    drawLineCalls.push_back({x1, y1, x2, y2, lineWidth});
  }
  // One pass, black and white: the frame around inline code is drawn in no other.
  enum RenderMode { BW, GRAYSCALE_LSB, GRAYSCALE_MSB };
  RenderMode getRenderMode() const { return BW; }
  void drawRoundedRect(int /*x*/, int /*y*/, int /*width*/, int /*height*/, int /*lineWidth*/, int /*cornerRadius*/,
                       bool /*state*/) const {}
  void fillRect(int x, int y, int width, int height, bool state = true) const {
    fillRectCalls.push_back({x, y, width, height, state});
  }

 private:
  Orientation held = Portrait;
  mutable Orientation live = Portrait;
};
