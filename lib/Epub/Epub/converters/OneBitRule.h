#pragma once

#include <cstdint>

// What the 1-bit rendition of a picture is for, and so how it is dithered (dither1Bit, DitherUtils.h).
enum class OneBitRule : uint8_t {
  // The picture diffused by itself.
  Itself,
  // The B/W pass of a picture whose 4-level rendition the gray passes draw over it (the reader's pictures): it takes
  // that rendition's blacks and whites.
  UnderGrays,
  // The reader's pictures under Images: Black & White. No gray pass follows: this is all of the picture there is.
  BlackAndWhite,
};
