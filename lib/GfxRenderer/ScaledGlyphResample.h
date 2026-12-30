#pragma once

// Glyph resampling for text drawn at a scale (GfxRenderer's renderCharAtScale): pure, so the host tests
// include it directly.
#include <GlyphKey.h>
#include <TextScale.h>

#include <algorithm>
#include <cstdint>

/// The scaled-mask cache's key for `cp`: a BMP code point (kind 0) or a glyph key's ID (kind 1); not cacheable for
/// anything else (a code point above the BMP renders uncached). The kind keeps a glyph ID from matching the code
/// point with the same 16 bits.
struct ScaledGlyphKey {
  uint16_t id;
  uint8_t kind;
  bool cacheable;
};

constexpr ScaledGlyphKey scaledGlyphKeyOf(const uint32_t cp) {
  if (cp <= 0xFFFF) return {static_cast<uint16_t>(cp), 0, true};
  if (glyph_key::is(cp)) return {glyph_key::glyphOf(cp), 1, true};
  return {0, 0, false};
}

/// One mask of GfxRenderer's scaled-glyph cache: what it was resampled from and for, and where its bits are (the
/// cache's budget and why it is keyed so: GfxRenderer.h). 16 B on the C3.
struct ScaledGlyphEntry {
  const void* fontData;  // EpdFontData for the style (stable per font object)
  uint32_t scaleRaw;     // the scale, TextScale::raw()
  uint16_t id;           // scaledGlyphKeyOf's id: a BMP codepoint or a glyph key's glyph ID
  uint16_t offset;       // byte offset into the cache's arena
  uint8_t sel;           // the drawMask the glyph was resampled for
  uint8_t w;
  uint8_t h;
  uint8_t kind;  // scaledGlyphKeyOf's kind: 0 codepoint, 1 glyph ID; the 16th byte on the C3
};

/// Whether `e` holds the mask asked for: the same font data, scale, drawMask and size, and the same key, its kind
/// as well as its id, so glyph ID 0x41 never serves 'A' (their ids are the same 16 bits), nor 'A' glyph ID 0x41.
constexpr bool scaledGlyphEntryMatches(const ScaledGlyphEntry& e, const void* fontData, const ScaledGlyphKey& key,
                                       const TextScale scale, const uint8_t sel, const int w, const int h) {
  return e.fontData == fontData && e.id == key.id && e.kind == key.kind && e.scaleRaw == scale.raw() && e.sel == sel &&
         e.w == w && e.h == h;
}

// A glyph enlarged this far or further is smoothed (emitSmoothedGlyphPixels). Below, its pixels are integrated over
// their areas like a shrunk glyph's. Measured against the letters drawn at their real size, 31 letters of four built-in
// faces at 12, 14 and 18 pt: smoothing is nearer to them in 96% of the letters at 1.4 and in all from 2, and further
// off at 1.1.
constexpr TextScale kSmoothedFrom = TextScale::percent(140);

// Enlarges one glyph with clean edges. `raw(x, y)` is the ink level, 0..3, of a pixel inside the source.
//
// Integrating areas gives a destination pixel that lies in one source pixel that pixel's level, which from 2x on is
// nearly every one: a drop cap at 4x had 4-pixel steps and a grey rim as wide. Here the source is read as a smooth
// surface, a quadratic B-spline over 3 x 3 pixels, which rounds the steps off. Its edge is as soft as a source pixel is
// wide, so it is made steeper by the scale around half ink, which leaves about one destination pixel of grey and keeps
// the strokes' weight.
//
// The method is that of matcha-reader PR #1044 ("fix: draw drop caps with clean edges", Eszter Schuffert, MIT), which
// has it for whole scales. Ours takes any scale, turns at 1.5 of the 3 levels, where theirs is 1.4 and about 3% bolder,
// and sums a source column once for all the destination pixels over it.
template <typename Raw, typename Emit>
static inline void emitSmoothedGlyphPixels(Raw&& raw, const int srcW, const int srcH, const int dstW, const int dstH,
                                           const TextScale scale, const uint8_t drawMask, Emit&& emit) {
  // Where in its source pixel a destination pixel's centre lies, in 64ths, and the weights of that pixel and its two
  // neighbours along one axis: they add up to 2^13, so ink is in 2^-26ths of a level and fits 32 bits.
  constexpr int kPhaseBits = 6;
  constexpr int kPhase = 1 << kPhaseBits;
  struct Along {
    int at;
    int32_t weight[3];
    Along(const int dst, const int32_t step) {
      const int32_t centre = (2 * dst + 1) * step / 2;  // 16.16
      at = centre >> 16;
      const int32_t after = (centre >> (16 - kPhaseBits)) & (kPhase - 1);
      const int32_t before = kPhase - after;
      weight[0] = before * before;
      weight[2] = after * after;
      weight[1] = 2 * kPhase * kPhase - weight[0] - weight[2];
    }
  };
  constexpr int32_t kHalfInk = 3 << 11;  // 1.5 levels in 2^-12ths
  // 8 fraction bits, up to 16: steeper than that no edge has grey left.
  const auto steepness = static_cast<int32_t>(std::min<uint32_t>(scale.raw() >> (TextScale::kShift - 8), 16 << 8));
  const int32_t step = scale.inverse16();

  for (int dstY = 0; dstY < dstH; dstY++) {
    const Along down(dstY, step);
    const auto column = [&](const int x) -> int32_t {
      if (x < 0 || x >= srcW) return 0;
      int32_t ink = 0;
      for (int j = 0; j < 3; j++) {
        const int y = down.at + j - 1;
        if (y >= 0 && y < srcH) ink += raw(x, y) * down.weight[j];
      }
      return ink;
    };
    int middle = -1;  // the source column columns[1] is of
    int32_t columns[3] = {0, 0, column(0)};
    for (int dstX = 0; dstX < dstW; dstX++) {
      const Along across(dstX, step);
      while (middle < across.at) {
        columns[0] = columns[1];
        columns[1] = columns[2];
        columns[2] = column(++middle + 1);
      }
      const int32_t ink =
          (columns[0] * across.weight[0] + columns[1] * across.weight[1] + columns[2] * across.weight[2]) >> 14;
      // 1.5 + (ink - 1.5) x scale, to the nearest level, in 2^-20ths.
      const int32_t level = ((2 << 20) + (ink - kHalfInk) * steepness) >> 20;
      if ((drawMask >> std::clamp<int32_t>(level, 0, 3)) & 0x01) emit(dstX, dstY);
    }
  }
}

// Resample one glyph to `scale`, reporting every destination pixel that must be drawn to
// `emit(dstX, dstY)`. Single source of truth for both consumers: the cache builder (which
// records the pixels into a 1-bit mask) and the uncached fallback (which draws them
// straight to the framebuffer). Keeping one copy of the maths is what stops the two from
// drifting apart — the cached and uncached paths must produce identical pixels.
//
// `drawMask` picks the ink levels that are emitted (bit n: level n), at every scale.
template <typename Emit>
static inline void emitScaledGlyphPixels(const uint8_t* const bitmap, const bool is2Bit, const int srcW, const int srcH,
                                         const int dstW, const int dstH, const TextScale scale, const uint8_t drawMask,
                                         Emit&& emit) {
  // The ESP32-C3 has no FPU, so the resampling runs in 16.16 fixed point: the scale becomes a source step once per
  // glyph, and the pixel loops are pure integer (the C3's M extension gives a hardware divider for the one division
  // per destination pixel).
  constexpr int FP_SHIFT = 16;  // inverse16()'s
  const int32_t invScaleFP = scale.inverse16();

  // Per-source-pixel raw ink level: 2-bit fonts carry 4 AA levels (0..3); 1-bit fonts map
  // to 0 or 3. Forced inline: with two loops to serve, -Os makes it a function, and a call a pixel costs the area
  // resampling below a third to a half more instructions on the C3.
  auto srcRaw = [&](const int sx, const int sy) __attribute__((always_inline)) -> uint8_t {
    const int pos = sy * srcW + sx;
    if (is2Bit) {
      const uint8_t byte = bitmap[pos >> 2];
      return (byte >> ((3 - (pos & 3)) * 2)) & 0x3;
    }
    const uint8_t byte = bitmap[pos >> 3];
    return ((byte >> (7 - (pos & 7))) & 1) ? 3 : 0;
  };

  if (scale >= kSmoothedFrom) {
    emitSmoothedGlyphPixels(srcRaw, srcW, srcH, dstW, dstH, scale, drawMask, emit);
    return;
  }

  // Area-weighted coverage resampling, for shrinking and for enlarging a little, which keeps the font's grayscale
  // AA. Nearest-neighbour sampling bloated each source pixel into a scale×scale solid block when
  // enlarging, so light-gray AA edge pixels (raw==1, 33% coverage) rendered as full-black blocks — the
  // jagged, over-bold look. When shrinking it skipped whole source rows and columns (every fourth at
  // 0.75), so a one-pixel stroke could vanish, stems came out uneven and no edge was gray.
  //
  // Here each destination pixel integrates the fractional source coverage over the source region it
  // maps back to (0..1), then re-quantizes that coverage into a 2-bit AA level (0=white .. 3=black).
  // That reconstructed level feeds the SAME multi-pass machinery body text uses: drawMaskFor2BitMode
  // decides, per render pass and darkness setting, whether this level draws into the current plane.
  // In grayscale render modes scaled text therefore emits true gray edge pixels (MSB/LSB planes)
  // instead of a hard 1-bit threshold; in BW mode every non-white level draws, matching the body
  // font's weight. (The caller derives the pixel state from the render mode: grayscale passes clear
  // the bit, only the BW pass honors the caller's pixelState.)
  //
  // Area integration in fixed point. Overlap extents are 16.16 and at most one source pixel
  // (1 << FP_SHIFT) each; the raw x h x w product needs 64 bits, which
  // RV32IM handles with a few integer multiplies — still an order of magnitude cheaper
  // than one soft-float op. Verified pixel-equivalent to the historical float path
  // (differences only at mathematically exact quantization ties, ~0.2% of AA edge
  // pixels, where the float result was itself rounding-dependent).
  const int64_t dstPixelAreaFP = static_cast<int64_t>(invScaleFP) * invScaleFP;
  int32_t srcY0FP = 0;
  for (int dstY = 0; dstY < dstH; dstY++, srcY0FP += invScaleFP) {
    const int32_t srcY1FP = srcY0FP + invScaleFP;
    const int sy0 = srcY0FP >> FP_SHIFT;
    const int sy1 = std::min(static_cast<int>((srcY1FP - 1) >> FP_SHIFT), srcH - 1);
    int32_t srcX0FP = 0;
    for (int dstX = 0; dstX < dstW; dstX++, srcX0FP += invScaleFP) {
      const int32_t srcX1FP = srcX0FP + invScaleFP;
      const int sx0 = srcX0FP >> FP_SHIFT;
      const int sx1 = std::min(static_cast<int>((srcX1FP - 1) >> FP_SHIFT), srcW - 1);

      int64_t covered = 0;
      for (int sy = sy0; sy <= sy1; sy++) {
        const int32_t hOverlapFP = std::min(srcY1FP, static_cast<int32_t>(sy + 1) << FP_SHIFT) -
                                   std::max(srcY0FP, static_cast<int32_t>(sy) << FP_SHIFT);
        if (hOverlapFP <= 0) continue;
        for (int sx = sx0; sx <= sx1; sx++) {
          const uint8_t raw = srcRaw(sx, sy);
          if (raw == 0) continue;
          const int32_t wOverlapFP = std::min(srcX1FP, static_cast<int32_t>(sx + 1) << FP_SHIFT) -
                                     std::max(srcX0FP, static_cast<int32_t>(sx) << FP_SHIFT);
          if (wOverlapFP <= 0) continue;
          covered += static_cast<int64_t>(raw) * hOverlapFP * wOverlapFP;
        }
      }
      // covered / dstPixelArea is 3x the ink fraction (raw already carries the x3 of the
      // source encoding); round to the nearest level 0..3. Mirrors the source font's raw
      // encoding so the drawMask logic is identical to the body-text per-pixel path.
      const uint8_t raw = static_cast<uint8_t>(std::min<int64_t>(3, (covered + dstPixelAreaFP / 2) / dstPixelAreaFP));
      if ((drawMask >> raw) & 0x01) {
        emit(dstX, dstY);
      }
    }
  }
}
