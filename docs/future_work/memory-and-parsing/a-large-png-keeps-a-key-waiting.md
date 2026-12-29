# A large PNG keeps a key waiting

Part of [Memory and parsing](../memory-and-parsing.md). Planned for: 2.61.

**Open (R407, what #1468 left).** The JPEG and GIF decoders ask for a waiting key as they go and stop; the PNG
decoder does not. Since #1468 the reader asks between two pictures, so a page key waits for one PNG at most, but for a
large one that is still long. Recorded so far: 4.2 s for a full-page cover (446x744) and 1.0 s for 512x512 on the X3,
3.0 s for a cover at 220x368 on the Murphy, 0.4 s for 440x310 on the Picco.

Three more waits of this kind:

- A key pressed while a page is being drawn waits for all PNGs of that page. The draw needs them.
- A tap on the screen does not count as waiting input: `HalGPIO::hasPendingInput()` asks for keys only. So a tap waits
  for the preparation where a key does not (R408).
- Before it prepares anything, the reader looks up which pictures of the next pages are ready
  (`EpubReaderActivity::stepImageWarmLocked()`). In a test book with many pictures a page that took 1 to 3 s
  (2026-12-29). It asks for a key between two pages, not between the pictures of a page. In ordinary books it is short
  (R410).

**Why it matters.** The first time a book's large pictures come up, the reader seems not to react.

**Where.** `PngToFramebufferConverter.cpp`; `CooperativeAbort::shouldAbortLongTask()` is what the others ask;
`Page::warmImageCaches()` (`stopForInput`) is the check between two pictures.

**Next step.** Let the PNG decoder ask for a key every few rows and give up its work, as the GIF decoder does. A stopped
PNG starts over, so a reader who turns pages quickly must not start the same large one again and again: see
[A page turn waits behind an image extraction](page-turn-waits-behind-an-image-extraction.md), which says why a PNG
cannot be parked like a JPEG.
