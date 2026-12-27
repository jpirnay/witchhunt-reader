# Pictures in a table are decoded twice

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: after 2.60, not picked yet.

**Open.** The first view of a page with pictures in a table decodes each picture a second time, for a gray version that
nothing reads: a table draws its pictures in black and white, and the gray pass leaves tables out. Found by reading the
code (2026-12-27); not seen on a reader.

**Why it matters.** Nothing wrong on the screen, but the first view takes about twice the decoding, and each picture
leaves one more file on the card. Such pages are not common.

**Where.** `PageTableFragment::hasUncachedImages()` and `warmCellImages()` (`lib/Epub/Epub/Page.cpp`), against
`Page::renderImagesFromGrayscaleCache()`.

**Next step.** Ask for the gray version of a table's picture only where something reads it (`ImageBlock::grayVariant()`
says Gray8), or draw it in the gray pass.
