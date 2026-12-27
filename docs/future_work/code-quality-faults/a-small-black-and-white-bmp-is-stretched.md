# A small black and white BMP is stretched

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: after 2.60, not picked yet.

**Open.** A BMP with one bit per pixel that is smaller than the screen is drawn larger than it is, with white lines
through it, and cut off at the right and bottom. Other small BMPs are drawn at their own size, as [Custom sleep images
are never scaled
up](../display-and-refresh.md#custom-sleep-images-are-never-scaled-up-crosspoint-4185-crossink-e36b25b1) says. Found by
reading the code (2026-12-27); not seen on a reader.

**Why it matters.** Rare, because it takes such a picture (sleep screen, Page Overlay, picture viewer, Home's picture
tile), but then it is so every time. A 240x400 picture on the X4 comes out twice as large, with every second line
missing.

**Where.** `GfxRenderer::drawBitmap1Bit()` (`lib/GfxRenderer/GfxRenderer.cpp`) takes the scale of the box also when it
is above 1. The contract of `drawBitmap()` in `GfxRenderer.h` says "never up". `FileBrowserActivity.cpp` guards itself
against it already.

**Next step.** Limit the scale to 1, with a host test for a picture smaller than its box.
