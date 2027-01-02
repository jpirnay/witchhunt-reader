#include "VerticalDraw.h"

#include <GfxRenderer.h>
#include <Utf8.h>

#include <cstring>

#include "VerticalOrientation.h"

namespace {

int scaled(const int raw, const TextScale scale) { return scale.isOne() ? raw : scale.apply(raw); }

// The advance of 一 unscaled; 0 in a font that has none.
int rawEm(const GfxRenderer& renderer, const int fontId, EpdFontFamily::Style style) {
  return emGlyphStyle(renderer, fontId, style) ? renderer.getTextAdvanceX(fontId, kColumnEmUtf8, style) : 0;
}

// How far a piece runs down the column, unscaled.
int rawColumnAdvance(const GfxRenderer& renderer, const int fontId, const char* piece, const bool upright,
                     const EpdFontFamily::Style style, const int em) {
  if (upright && em > 0) return em;
  return renderer.getTextAdvanceX(fontId, piece, style);
}

int ascenderOf(const GfxRenderer& renderer, const int fontId, const TextScale scale) {
  return scale.isOne() ? renderer.getFontAscenderSize(fontId) : renderer.getFontAscenderSizeScaled(fontId, scale);
}

void drawIn(const GfxRenderer& renderer, const int fontId, const int x, const int y, const char* text,
            const EpdFontFamily::Style style, const TextScale scale, const bool black) {
  if (scale.isOne()) {
    renderer.drawFormedText(fontId, x, y, text, black, style);
  } else {
    renderer.drawFormedTextScaled(fontId, x, y, text, black, style, scale);
  }
}

// How far an upright piece's ink moves in the reader's frame: right by dx, down by dy.
struct Shift {
  int dx = 0;
  int dy = 0;
};

// The ink of `cp` at `scale`. False when the font has no glyph of its own (a lookalike or U+FFFD is never placed) or no
// ink for it.
bool scaledInk(const GfxRenderer& renderer, const int fontId, const uint32_t cp, const EpdFontFamily::Style style,
               const TextScale scale, GlyphInk& ink) {
  if (!renderer.hasGlyph(fontId, cp, style) || !renderer.getGlyphInk(fontId, cp, style, ink)) return false;
  ink.left = scaled(ink.left, scale);
  ink.width = scaled(ink.width, scale);
  ink.top = scaled(ink.top, scale);
  ink.height = scaled(ink.height, scale);
  return true;
}

// The ink of a piece of advance `adv` reflected through the centre of its em cell, or moved halfway there when the
// marks are centred.
Shift reflected(const GlyphInk& ink, const int em, const int adv, const bool centred) {
  const int b = (em * 88 + 50) / 100;
  Shift shift;
  shift.dx = 2 * (adv / 2) - 2 * ink.left - ink.width;
  shift.dy = em - 2 * b + 2 * ink.top - ink.height;
  if (centred) {
    shift.dx /= 2;
    shift.dy /= 2;
  }
  return shift;
}

// The shift that places the upright `cp`, of ink `ink` and advance `adv` at `scale`, in an em cell.
Shift shiftOf(const GfxRenderer& renderer, const int fontId, const uint32_t cp, const EpdFontFamily::Style style,
              const TextScale scale, const GlyphInk& ink, const int em, const int adv, const ColumnMarks marks) {
  const bool centred = marks == ColumnMarks::Centred;
  switch (uprightPlacementOf(cp, marks)) {
    case UprightPlacement::None:
      return {};
    case UprightPlacement::SmallKana: {
      Shift shift;
      shift.dx = (em * 10 + 50) / 100;
      shift.dy = -shift.dx;
      return shift;
    }
    case UprightPlacement::Reflect:
      return reflected(ink, em, adv, centred);
    case UprightPlacement::Colon: {
      Shift shift = reflected(ink, em, adv, centred);
      // ； moves along the column as ： does: reflected by its own ink, the tail below its baseline would carry its
      // dot out of the top of the cell (Noto Sans CJK SC: 0.04 em above it).
      GlyphInk colon;
      if (cp != kColonCodepoint && scaledInk(renderer, fontId, kColonCodepoint, style, scale, colon)) {
        shift.dy = reflected(colon, em, adv, centred).dy;
      }
      return shift;
    }
  }
  return {};
}

// A scan pass's record of ： where a ； will be placed by its ink, as rawEm records 一: an unprewarmed glyph is a miss
// on an SD or TTF font.
void recordColonFor(const GfxRenderer& renderer, const int fontId, const char* text, const EpdFontFamily::Style style,
                    const ColumnMarks marks) {
  if (marks == ColumnMarks::Standard || strstr(text, kSemicolonUtf8) == nullptr) return;
  if (renderer.hasGlyph(fontId, kColonCodepoint, style)) (void)renderer.getTextAdvanceX(fontId, kColonUtf8, style);
}

}  // namespace

bool columnInk(const GfxRenderer& renderer, const int fontId, const uint32_t cp, const EpdFontFamily::Style style,
               const ColumnMarks marks, int& inkStart, int& inkSize, int& cell) {
  if (!drawsUpright(cp, marks)) return false;
  GlyphInk ink;
  if (!scaledInk(renderer, fontId, cp, style, TextScale(), ink)) return false;
  const int em = columnEm(renderer, fontId, style, TextScale());
  const Shift shift = shiftOf(renderer, fontId, cp, style, TextScale(), ink, em, ink.advance, marks);
  inkStart = (em * 88 + 50) / 100 - ink.top + shift.dy;
  inkSize = ink.height;
  cell = em;
  return true;
}

bool emGlyphStyle(const GfxRenderer& renderer, const int fontId, EpdFontFamily::Style& style) {
  if (renderer.hasGlyph(fontId, kColumnEmCodepoint, style)) return true;
  const auto upright = static_cast<EpdFontFamily::Style>(style & ~EpdFontFamily::ITALIC);
  if (upright == style || !renderer.hasGlyph(fontId, kColumnEmCodepoint, upright)) return false;
  style = upright;
  return true;
}

int columnEm(const GfxRenderer& renderer, const int fontId, const EpdFontFamily::Style style, const TextScale scale) {
  const int raw = rawEm(renderer, fontId, style);
  return raw > 0 ? scaled(raw, scale) : ascenderOf(renderer, fontId, scale);
}

int verticalTextAdvance(const GfxRenderer& renderer, const int fontId, const char* text,
                        const EpdFontFamily::Style style, const TextScale scale, const ColumnMarks marks) {
  const int em = rawEm(renderer, fontId, style);
  char piece[kMaxColumnRunBytes + 1];
  int raw = 0;
  bool upright = false;
  while (const size_t length = nextColumnPiece(text, marks, upright)) {
    memcpy(piece, text, length);
    piece[length] = '\0';
    raw += rawColumnAdvance(renderer, fontId, piece, upright, style, em);
    text += length;
  }
  return scaled(raw, scale);
}

void drawTextVertical(const GfxRenderer& renderer, const int fontId, const int x, const int y, const char* text,
                      const EpdFontFamily::Style style, const TextScale scale, const ColumnMarks marks,
                      const bool black) {
  if (renderer.isFontCacheScanning()) {
    // Record 一 in this style too: the draw below measures with it, and an unprewarmed glyph is a miss on SD/TTF fonts.
    (void)rawEm(renderer, fontId, style);
    recordColonFor(renderer, fontId, text, style, marks);
    drawIn(renderer, fontId, x, y, text, style, scale, black);
    return;
  }
  const GfxRenderer::Orientation reader = renderer.getHeldOrientation();
  const GfxRenderer::Orientation content = renderer.getOrientation();
  const int readerWidth = renderer.getScreenWidth(reader);
  const int ascender = ascenderOf(renderer, fontId, scale);
  const int rawOne = rawEm(renderer, fontId, style);
  const int em = rawOne > 0 ? scaled(rawOne, scale) : ascender;
  const int axis = columnAxis(y + ascender, em);

  char piece[kMaxColumnRunBytes + 1];
  int rawBefore = 0;
  bool upright = false;
  while (const size_t length = nextColumnPiece(text, marks, upright)) {
    memcpy(piece, text, length);
    piece[length] = '\0';
    text += length;
    const int pen = x + scaled(rawBefore, scale);
    rawBefore += rawColumnAdvance(renderer, fontId, piece, upright, style, rawOne);
    if (!upright) {
      drawIn(renderer, fontId, pen, y, piece, style, scale, black);
      continue;
    }
    const int adv = scaled(renderer.getTextAdvanceX(fontId, piece, style), scale);
    Shift shift;
    const uint32_t cp = firstCodepointOf(piece);
    GlyphInk ink;
    if (uprightPlacementOf(cp, marks) != UprightPlacement::None && scaledInk(renderer, fontId, cp, style, scale, ink)) {
      shift = shiftOf(renderer, fontId, cp, style, scale, ink, em, adv, marks);
    }
    renderer.setDrawOrientation(reader);
    drawIn(renderer, fontId, readerWidth - 1 - axis - adv / 2 + shift.dx,
           pen + (em * 88 + 50) / 100 - ascender + shift.dy, piece, style, scale, black);
    renderer.setDrawOrientation(content);
  }
}

void drawCombinedVertical(const GfxRenderer& renderer, const int fontId, const int x, const int y, const char* text,
                          const EpdFontFamily::Style style, const TextScale scale, const bool black) {
  if (renderer.isFontCacheScanning()) {
    (void)rawEm(renderer, fontId, style);
    drawIn(renderer, fontId, x, y, text, style, scale, black);
    return;
  }
  const GfxRenderer::Orientation reader = renderer.getHeldOrientation();
  const GfxRenderer::Orientation content = renderer.getOrientation();
  const int readerWidth = renderer.getScreenWidth(reader);
  const int ascender = ascenderOf(renderer, fontId, scale);
  const int rawOne = rawEm(renderer, fontId, style);
  const int em = rawOne > 0 ? scaled(rawOne, scale) : ascender;
  const int axis = columnAxis(y + ascender, em);

  // A run wider than the em is shrunk to it, on top of the line's own scale.
  const int rawWidth = renderer.getTextAdvanceX(fontId, text, style);
  const int width = scaled(rawWidth, scale);
  const TextScale runScale = width > em && em > 0 ? scale * TextScale::ratio(em, width) : scale;
  const int runWidth = scaled(rawWidth, runScale);
  const int runEm = rawOne > 0 ? scaled(rawOne, runScale) : ascenderOf(renderer, fontId, runScale);
  const int runAscender = ascenderOf(renderer, fontId, runScale);

  renderer.setDrawOrientation(reader);
  drawIn(renderer, fontId, readerWidth - 1 - axis - runWidth / 2,
         x + (em - runEm) / 2 + (runEm * 88 + 50) / 100 - runAscender, text, style, runScale, black);
  renderer.setDrawOrientation(content);
}
