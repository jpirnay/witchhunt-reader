# A heading in a large built-in size is slow to draw

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: after 2.60, not picked yet.

**Open.** The built-in font's sizes above 18 pt are the 18 pt characters, scaled. A page with text at 18 pt or more and
a heading in a further size keeps its characters in two places, but the search stops after the first. Each character of
the second is unpacked again every time it is drawn. The page looks right. Found by reading the code (2026-12-27); not
seen on a reader.

**Why it matters.** 5.6 to 7.6 ms for each such character, by the comments in the code. It takes a built-in font at a
large size; card fonts are not affected.

**Where.** `FontDecompressor::getBitmap()` (`lib/EpdFont/FontDecompressor.cpp`) leaves its loop after the first slot of
a face; `prewarmCache()` fills the second.

**Next step.** Go on to the next slot, with a host test that prepares one face twice. In the same function: when a
character cannot be unpacked, its slot keeps the name of the one before over half-written bytes. Clear the name first.
That takes damaged font data, so it is very rare.
