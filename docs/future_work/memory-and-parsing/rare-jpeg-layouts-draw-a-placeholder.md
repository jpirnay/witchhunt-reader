# Rare JPEG layouts draw a placeholder

Part of [Memory and parsing](../memory-and-parsing.md).

**Accepted.** These are the smaller conformance gaps the image decoder review of 2026-11-30 found (C10). Each makes a
valid JPEG draw the framed placeholder, draw wrong, or draw at a coarser scale than it could:

- **Baseline (TJpgDec):**
  - SOF1 (extended sequential) with 8-bit samples is refused, although the baseline decoder could read it.
  - Fill bytes (`0xFF` repeated) before a marker or an RSTn break the header parse: the second `0xFF` is read as the
    marker, and the next two bytes as its length.
  - An empty segment (length 2) is refused.
  - Colour 4:4:0 (luma 1x2) is refused. A camera's 4:2:2 photo turned 90° without re-encoding comes out as 4:4:0.
    The reviewer rated support as nearly free.
  - Colour 4:1:1 (luma 4x1) is refused.
- **Progressive (ProgressiveJpeg), from the reviewer's harness:**
  - A colour frame whose luma is not at the largest sampling factor is refused.
  - Duplicate component ids: a scan's selector takes the last component with that id.
  - A DQT redefined after luma's first scan is not honoured. The reviewer measured a largest pixel difference of 109
    levels.
  - A decode that hits a capacity limit and retries at 1/8 is not stamped coarse, so it is never decoded again at a
    finer scale.
- A 2000x3 picture is refused, because its height scales to 0.

**Why it is accepted.** None of these turned up in a census of 2026-12-02. The census covered 179 distinct EPUBs on the
maintainer's machine (the test corpus and a personal library). Their 775 JPEGs, in 98 books, were all SOF0 (752) or
SOF2 (23). Every colour JPEG was 4:4:4 or 4:2:0; the grey ones were 1x1, plus one 2x2, which master decodes. Gray at any
sampling (#967), table selectors (#970), redefined tables (#998) and a missing EOI (#970) are already fixed.

**Where.**

- Baseline: `lib/TJpgDec/src/tjpgd.c`, `jd_prepare`. The SOF0 case checks the sampling factors. SOF1 falls into the
  list of refused frame types.
- Progressive: `lib/ProgressiveJpeg/ProgressiveJpeg.cpp`, the SOF2 parse (luma at the largest factor) and `indexStep`.
- The coarse stamp: `PixelCache::PXC_MAGIC_COARSE` (`PixelCache.h`).

**Next step.** Take one up only when a book that shows it is reported. 4:4:0 is the likeliest of them in practice and
the cheapest to add.
