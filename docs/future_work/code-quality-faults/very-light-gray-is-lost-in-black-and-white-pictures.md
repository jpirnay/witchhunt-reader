# Very light gray is lost in black and white pictures

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: after 2.60, not picked yet.

**Open (R395).** With **Images** on "Black & White", an area of very light gray comes out white. In a small drawing of
a lighthouse the two beams of light (gray 225 of 255) were gone but for two stray dots. CrossPoint's black and white
mode shows them as a light pattern of dots. Seen on the X3 (2026-12-28, master `1aec68062`) while the pictures of the
[comparison](../../feature-comparison.md#rendering-comparisons) were taken, where that page is shown. Not tried with
the pictures in gray.

**Why it matters.** Pale parts of a drawing or a map can disappear. Text and lines are not affected.

**Where.** The one-bit Atkinson dither passes on 6/8 of the error, so a flat area of 225 or lighter never collects
enough of it for a dot. That is computed from the formula for a flat area, not measured, and it was so before #1300 too.
The other side of it is that paper which is not quite white stays clean.

**Next step.** The owner decides whether pictures are to change at all. If so: compare a page of photos and a page of
drawings before and after, on the glass.
