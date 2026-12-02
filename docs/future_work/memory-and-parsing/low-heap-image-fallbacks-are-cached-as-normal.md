# Low-heap image fallbacks are cached as normal

Part of [Memory and parsing](../memory-and-parsing.md).

**Accepted.** When the heap is short, a decode can take a cheaper path instead of failing. The result is then cached as
if it were the normal picture. It is not stamped coarse, so it is never decoded again once memory is back. The
fallbacks:

- **JPEG area carry.** With no heap for the area carry (about 3 bytes per column), block edges are averaged per block.
- **JPEG dither band.** If the dither band cannot be allocated, the 1-bit cache is drawn with ordered dithering instead
  of Atkinson.
- **JPEG error-diffusion ditherer.** If it cannot be allocated, the decode uses Bayer.
- **PNG 1-bit ditherer.** If it cannot be allocated, the decode uses Bayer.

Only a decode that steps down a scale is stamped coarse and decoded again later
(`PixelCache::PXC_MAGIC_COARSE`, `ImageBlock::CoarseRedecodeScope`).

**Why it is accepted.** No kept device log shows one of these fallbacks. The differences are small: block-edge rounding,
or one dither pattern instead of another. The image decoder review of 2026-11-30 found this by reading the code
(C9). Nothing was run.

**Where.**

- `JpegToFramebufferConverter.cpp`:
  - the area carry: "No heap for the ... area carry";
  - the dither band: "OOM allocating ... dither band";
  - the ditherers: "Failed to allocate Atkinson ditherer" and "Failed to allocate diffused Bayer ditherer".
- `PngToFramebufferConverter.cpp`, in `decode`: `dither.atkinson1Bit` and the companion's, each null when its
  allocation fails. A null ditherer means ordered Bayer.

**Next step.** If a log ever shows one of these, stamp that cache with the coarse magic, so the next decode with memory
to spare replaces it.
