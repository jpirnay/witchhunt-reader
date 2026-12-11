# Image decoder speedups below the bar

Part of [Memory and parsing](../memory-and-parsing.md).

**Accepted.** The image decoder review of 2026-11-30 left the speedups below. All of its larger ones have shipped:

- the MCU-row strip (#972);
- the area-average taps (#975);
- table Huffman in uzlib (#983);
- in-place cache finalize (#988);
- the PNG palette tables (#990);
- the half-scale IDCT and fused bit reader (#993).

What is left is worth a few percent of a cold decode, or concerns a rare format. The decision of 2026-12-02 was to
change the decoders only for a clear compatibility problem or a real performance problem.

- **P6, progressive JPEG.** Four ideas: walk the AC-refinement tail with a count of trailing zeros over a zigzag mask;
  skip IDCT rows and use symmetry; stop indexing after the last scan that is needed (18-25 % fewer bytes read); and use
  a per-column table in `decodeResized` instead of a 64-bit division per pixel. The reviewer guessed about 0.25 s on one
  large progressive picture. Nothing was measured on a device. Progressive JPEGs were 23 of 775 JPEGs in the census of
  2026-12-02 (179 EPUBs on the maintainer's machine).
- **P7, PNG Paeth and Average filters.** Handle the first `bpp` bytes before the loop, so the loop has no per-byte
  `i >= bpp` checks, and keep `a` and `c` in registers. On the host this went from 6-7 to 3.5-4.2 ns per byte, an
  estimated 10-17 % of a photo PNG's decode. Photo PNGs are rare in books: PNGs were 102 of 889 pictures in the census.
  Nothing was measured on a device.
- **P10.** Dither straight into a packed 2-bit row that is the cache row, then draw and copy it per band. Estimated at
  about 5 %; the framebuffer writes alone are about 4 % (#923).
- **P11.** Five smaller ones, estimated at 1-3 % each:
  - `Storage.exists(cachePath)` on every decode, for a trace log;
  - JPEG headers parsed twice (`getModeFromHeader`, then `jd_prepare`);
  - 512-byte and unaligned source reads after a parked decode resumes;
  - chroma dequantised and then discarded when the output is grey;
  - Atkinson's out-of-line, no-op `adjustPixel`.

**Where.**

- `lib/ProgressiveJpeg/ProgressiveJpeg.cpp`: `decodeAcRefine`, `indexStep`, `decodeResized`.
- `lib/PngDecoder/PngStreamDecoder.cpp`: `decodeFilteredRow`.
- `lib/Epub/Epub/converters/JpegToFramebufferConverter.cpp`.

**Next step.** Take one only with an X3 measurement that shows it matters for a real book. Use the cycle-counter split
of #969 (a draft, closed unmerged; its patch is `refs/pull/969/head`): around `jd_decomp_rows`, inside the output
callback, inside the input callback.
