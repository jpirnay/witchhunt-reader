#pragma once
// Host-test shim for GfxRenderer — resolves ahead of lib/GfxRenderer/GfxRenderer.h
// via include-path order (this directory is listed before lib/GfxRenderer, which is
// on the include path last, for GlyphRun.h only).
//
// Implements exactly the measurement/draw surface that ParsedText.cpp and
// TextBlock.cpp use, with deterministic fixed-width metrics:
//   - every codepoint advances GLYPH_W pixels (scaled by the per-word scale)
//   - space advance is SPACE_W, kerning is kerningPx for every pair (0 unless a test sets it)
//   - ascender is ASCENDER, scaled variants multiply and round
//   - font WIDE_FONT (a word font of another family) has WIDE_GLYPH_W, WIDE_SPACE_W and WIDE_ASCENDER instead
// drawText/drawTextScaled calls are recorded so tests can assert baseline
// alignment and per-word scales; drawGlyphRun calls likewise.
//   - shapingFace asks the test's seam (shapingFaceSource; null: no font shapes), every font's base scale is 1, and
//     prefetchGlyphRun counts its calls (prefetchedRuns)

#include <EpdFontFamily.h>
#include <GlyphRun.h>
#include <TextScale.h>

#include <cstdint>
#include <string>
#include <vector>

#include "Epub/CjkPunctuation.h"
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
  static constexpr int WIDE_FONT = 7;
  static constexpr int WIDE_GLYPH_W = 15;
  static constexpr int WIDE_SPACE_W = 8;
  static constexpr int WIDE_ASCENDER = 20;
  // A font with no CJK glyphs, as a Latin reader font: it draws each CJK character as its replacement glyph, which
  // advances GLYPH_W like everything else, and hasGlyph says it has none of them.
  static constexpr int LATIN_FONT = 9;
  // A Simplified Chinese face's ！？: drawn in the left of their advance (Noto Sans CJK SC: ！ x 186-314 of 1000),
  // where the default face centres them as a Traditional Chinese or Japanese one does. Everything else as the default
  // face.
  static constexpr int SC_FONT = 11;
  static int glyphW(const int fontId) { return fontId == WIDE_FONT ? WIDE_GLYPH_W : GLYPH_W; }
  static int ascender(const int fontId) { return fontId == WIDE_FONT ? WIDE_ASCENDER : ASCENDER; }

  struct DrawCall {
    std::string text;
    int fontId;
    int x;
    int y;
    TextScale scale;
    EpdFontFamily::Style style;
    Orientation frame;  // the live orientation at the call
    bool black;
    int32_t spacingFP = 0;
  };
  mutable std::vector<DrawCall> drawCalls;

  struct LineCall {
    int x1;
    int y1;
    int x2;
    int y2;
    int width;
    Orientation frame;  // the live orientation at the call
  };
  mutable std::vector<LineCall> drawLineCalls;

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

  static int countCodepoints(const char* text) {
    int count = 0;
    for (const auto* p = reinterpret_cast<const unsigned char*>(text); *p != 0; ++p) {
      if ((*p & 0xC0) != 0x80) ++count;  // count UTF-8 lead bytes
    }
    return count;
  }

  // --- Measurement surface used by ParsedText ---
  int getSpaceWidth(const int fontId, EpdFontFamily::Style /*style*/ = EpdFontFamily::REGULAR) const {
    return fontId == WIDE_FONT ? WIDE_SPACE_W : SPACE_W;
  }
  // Test seam: called on every measurement, so a test can count them. Null: nothing.
  inline static void (*onTextAdvance)() = nullptr;
  int32_t letterSpacingFP(const int fontId, const int hundredths) const {
    return stub_letter_spacing::fp(ascender(fontId), hundredths);
  }
  int getTextAdvanceX(const int fontId, const char* text, EpdFontFamily::Style /*style*/,
                      const int32_t spacingFP = 0) const {
    if (onTextAdvance != nullptr) onTextAdvance();
    return countCodepoints(text) * glyphW(fontId) + stub_letter_spacing::width(text, spacingFP);
  }
  // Where a glyph's ink sits in its advance, as a CJK font draws its marks: an opening bracket on the right half,
  // a closing bracket, 。 and 、 on the left half, the other marks centred; anything else fills its advance.
  bool getGlyphInk(const int fontId, const uint32_t cp, const EpdFontFamily::Style /*style*/, GlyphInk& ink) const {
    const int adv = glyphW(fontId);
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
    // the whole em box. ：； are drawn as a Simplified Chinese font draws them (Noto Sans CJK SC): in the left half,
    // ： from the baseline to 0.6 em above it, ； with the same top and a tail 0.2 em below the baseline. SC_FONT's
    // ！？ likewise.
    if (cls == CjkPunctuation::Class::Comma || cls == CjkPunctuation::Class::FullStop) {
      ink.top = ink.height = (adv * 3 + 5) / 10;
    } else if (cp == 0xFF1A || cp == 0xFF1B) {
      ink.left = cp == 0xFF1A ? adv / 5 : adv / 10;
      ink.width = adv / 5;
      ink.top = (adv * 6 + 5) / 10;
      ink.height = cp == 0xFF1A ? ink.top : ink.top + (adv * 2 + 5) / 10;
    } else if (fontId == SC_FONT && (cp == 0xFF01 || cp == 0xFF1F)) {
      // From the baseline to 0.75 em above it, in the second fifth of the advance.
      ink.left = adv / 5;
      ink.width = adv / 5;
      ink.top = (adv * 75 + 50) / 100;
      ink.height = ink.top;
    } else {
      ink.top = (adv * 88 + 50) / 100;
      ink.height = adv;
    }
    ink.advance = adv;
    return true;
  }
  // Set by a test to model a font-cache scan pass; hasGlyphQueries records the hasGlyph queries made while it is set.
  mutable bool scanning = false;
  mutable std::vector<std::pair<uint32_t, EpdFontFamily::Style>> hasGlyphQueries;
  mutable int hasGlyphCalls = 0;
  // Test seam: the characters a font lacks. Null: LATIN_FONT's alone.
  inline static bool (*lacks)(int fontId, uint32_t cp) = nullptr;
  int compactFont = -1;
  // compactFont's italic keeps the full-width marks and lacks only the characters between them, as font-family-compact
  // leaves one. False: it has nothing beyond Latin.
  bool compactKeepsMarks = false;
  bool hasGlyph(const int fontId, const uint32_t cp, const EpdFontFamily::Style style) const {
    ++hasGlyphCalls;
    if (fontId == compactFont && (style & EpdFontFamily::ITALIC) && cp >= 0x300 &&
        !(compactKeepsMarks && CjkPunctuation::classOf(cp) != CjkPunctuation::Class::None)) {
      return false;
    }
    if (scanning) hasGlyphQueries.emplace_back(cp, style);  // only a scan test pays for the allocation
    if (lacks != nullptr && lacks(fontId, cp)) return false;
    return fontId != LATIN_FONT || cp < 0x2E80;
  }
  // The space's advance and its kerning with both neighbours, summed and snapped once, as GfxRenderer's is. The shim's
  // space kerns with nothing unless a test sets spaceKernFP.
  int getSpaceAdvance(const int fontId, const uint32_t leftCp, const uint32_t rightCp,
                      const EpdFontFamily::Style style) const {
    return snapSpaceAdvance(fontId, spaceGlyphAdvanceFP(fontId, style) + kerningFP(fontId, leftCp, ' ', style) +
                                        kerningFP(fontId, ' ', rightCp, style));
  }
  int32_t spaceGlyphAdvanceFP(const int fontId, const EpdFontFamily::Style style) const {
    return static_cast<int32_t>(getSpaceWidth(fontId, style)) << 4;
  }
  // Test seam: a pair's kerning with the space, 4.4 fixed point. Null: none.
  inline static int32_t (*spaceKernFP)(int fontId, uint32_t leftCp, uint32_t rightCp,
                                       EpdFontFamily::Style style) = nullptr;
  int32_t kerningFP(const int fontId, const uint32_t leftCp, const uint32_t rightCp,
                    const EpdFontFamily::Style style) const {
    return spaceKernFP != nullptr && (leftCp == ' ' || rightCp == ' ') ? spaceKernFP(fontId, leftCp, rightCp, style)
                                                                       : 0;
  }
  int snapSpaceAdvance(int /*fontId*/, const int32_t totalFP) const { return (totalFP + 8) >> 4; }
  // The kerning of every code point pair, in pixels: a test of the gaps that take none sets it.
  int kerningPx = 0;
  int getKerning(int /*fontId*/, uint32_t /*leftCp*/, uint32_t /*rightCp*/, EpdFontFamily::Style /*style*/) const {
    return kerningPx;
  }
  int getFontAscenderSize(const int fontId) const { return ascender(fontId); }
  int getFontAscenderSizeScaled(const int fontId, const TextScale scale) const { return scale.apply(ascender(fontId)); }
  int getLineHeight(int /*fontId*/) const { return LINE_HEIGHT; }
  int getLineHeightScaled(int /*fontId*/, const TextScale scale) const { return scale.apply(LINE_HEIGHT); }
  // What layout asked each font to get ready for, in order.
  struct ReadyCall {
    int fontId;
    std::string text;
  };
  mutable std::vector<ReadyCall> readyCalls;
  void ensureFontReady(const int fontId, const char* utf8Text) const { readyCalls.push_back({fontId, utf8Text}); }

  // --- Render surface used by TextBlock ---
  bool isFontCacheScanning() const { return scanning; }
  int getTextWidth(int fontId, const char* text, EpdFontFamily::Style style = EpdFontFamily::REGULAR) const {
    return getTextAdvanceX(fontId, text, style);
  }
  int getTextWidthScaled(int fontId, const char* text, EpdFontFamily::Style style, const TextScale scale) const {
    return scale.apply(getTextAdvanceX(fontId, text, style));
  }
  // The page's words come formed (drawFormedText); this stub records both entry points alike.
  void drawFormedText(int fontId, int x, int y, const char* text, bool black = true,
                      EpdFontFamily::Style style = EpdFontFamily::REGULAR, const int32_t spacingFP = 0) const {
    drawCalls.push_back({text, fontId, x, y, TextScale(), style, live, black, spacingFP});
  }
  void drawFormedTextScaled(int fontId, int x, int y, const char* text, bool black, EpdFontFamily::Style style,
                            const TextScale scale, const int32_t spacingFP = 0) const {
    drawCalls.push_back({text, fontId, x, y, scale, style, live, black, spacingFP});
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
  // The glyph-ID prefetch of a build's warm step: counted per batch and per run, with batch payloads recorded.
  mutable int prefetchedRuns = 0;
  mutable int prefetchBatches = 0;
  struct PrefetchBatchCall {
    int fontId;
    EpdFontFamily::Style style;
    std::vector<uint16_t> glyphs;
  };
  mutable std::vector<PrefetchBatchCall> prefetchBatchCalls;
  void prefetchGlyphs(const int fontId, const uint16_t* glyphs, const size_t count,
                      const EpdFontFamily::Style style) const {
    ++prefetchBatches;
    prefetchBatchCalls.push_back({fontId, style, std::vector<uint16_t>(glyphs, glyphs + count)});
  }
  void prefetchGlyphRun(int /*fontId*/, const GlyphRun& /*run*/, EpdFontFamily::Style /*style*/) const {
    ++prefetchedRuns;
  }
  void drawLine(int x1, int y1, int x2, int y2, int lineWidth, bool /*state*/) const {
    drawLineCalls.push_back({x1, y1, x2, y2, lineWidth, live});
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
