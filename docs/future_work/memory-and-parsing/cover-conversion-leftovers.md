# Cover conversion: a fixed MCU strip, a decoder on the stack, a PNG decoded per size

Part of [Memory and parsing](../memory-and-parsing.md).

**Accepted.** These are three findings from the image decoder review of 2026-11-30 (H4, H5, P8). The cover path turns a
book's cover into BMP thumbnails: `ImageToBmp`, `JpegToBmpConverter` and `PngToBmpConverter`. Each finding costs
something only once per cover and size, because the BMPs are kept.

- **H4, the JPEG MCU strip is always 16 rows.** The strip is `MAX_MCU_HEIGHT` rows of the source width. A grey or
  4:4:4 cover needs 8 rows, and a decode at 1/4 needs a quarter of that. The strip comes from the lent region when
  there is one. That change followed the X3 refusing covers for heap on 2026-09-26. So the extra rows cost heap only
  when no region is lent.
- **H5, `PngStreamDecoder` is on the stack.** It takes about 4.5 KB in `pngFileToBmpStreamInternal`. Every caller
  found is activity code outside `render()`, which runs on the 16 KB loop task: Home, Book Info, the reader's cover,
  the finished-book screen, the sleep screen. No stack overflow has been seen there.
- **P8, a PNG cover is decoded once per thumbnail size.** A JPEG cover feeds every size from one decode
  (`JpegThumbSession`). A PNG cover is decoded again for each size (`PngDecodeSession`, one target).

**Why it is accepted.** Each one is paid once per book. None has shown up as a failure or a wait that anyone noticed.

**Where.**

- `lib/JpegToBmpConverter/JpegToBmpConverter.cpp`: `mcuBytes` in the row pipeline's setup.
- `lib/PngToBmpConverter/PngToBmpConverter.cpp`: `pngFileToBmpStreamInternal` and `PngDecodeSession`.
- `lib/Epub/Epub.cpp`: the thumbnail generation, which calls `ImageToBmp::convert`.

**Next step.** None planned. Size the strip from the frame's sampling and scale if a cover runs out of heap with no
region lent. Move the decoder to the heap if a stack high-water mark ever comes close.
