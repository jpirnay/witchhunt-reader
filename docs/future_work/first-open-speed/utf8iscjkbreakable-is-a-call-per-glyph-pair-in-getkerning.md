# `utf8IsCjkBreakable` is a call per glyph pair in `getKerning`

Part of [First-open speed](../first-open-speed.md).

**What is open.** `EpdFont::getKerning` asks `utf8IsCjkBreakable` about both code points of every pair. The function is
`inline` in `lib/Utf8/Utf8.h` with a first test `cp < 0x1100` for Latin text, but the X3's firmware build calls it as a
function: it took 13.5 ms under its own name in the profile of the chapter build (2026-12-23).

**Why it matters.** Small on its own, and a cheap fix: keep the `cp < 0x1100` test inline at the call and leave the range
list out of line.

**Where.** `EpdFont::getKerning` (`lib/EpdFont/EpdFont.cpp`), `utf8IsCjkBreakable` (`lib/Utf8/Utf8.h`).

**Estimate.** Up to ~13 ms a chapter on the X3.

**Next step.** Split the function into an inline fast test and an outlined range check, confirm in the X3 ELF that the
call is gone from `getKerning`, and A/B it together with another small item if alone it is within noise.
