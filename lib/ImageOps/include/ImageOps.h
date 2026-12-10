#pragma once

// Ported from crosspoint-reader PR #4575 (gkaindl, Co-authored-by: Uri Tauber).

#include <cstddef>
#include <cstdint>

#include "ImageOpsConfig.h"

namespace imageops {

// Convert 8 rows of 8 packed 2bpp pixels (MSB-first, two bytes per row pointer) into 16 plane bytes:
// planes[c] = low bits of column c, planes[8 + c] = high bits; row 0 is bit 7.
// Rows may alias each other and need not be contiguous or aligned. All 8 pointers must be valid;
// output must not overlap rows or the pointer array.
void packed2BitTile8x8ToPlanes(const uint8_t* const rows[8], uint8_t* planes);

// Read 3*count packed R,G,B bytes and write count gray bytes using (77*R + 150*G + 29*B) >> 8.
// Input/output must not overlap; no alignment or padding required.
void rgb24ToGraySpan(const uint8_t* input, uint8_t* output, size_t count);

// Same contract as rgb24ToGraySpan, with input byte order B,G,R.
void bgr24ToGraySpan(const uint8_t* input, uint8_t* output, size_t count);

}  // namespace imageops
