# Smaller doubles

Part of [Code quality clean-up](../code-quality-clean-up.md). Planned for: after 2.60, not picked yet.

**Open.** Each is code that stands two or more times:
- XTC covers and thumbnails have their own copy of the row reader, the BMP header and the dithering (`lib/Xtc/Xtc.cpp`).
- Five XML parsers of a book share the same frame (`ContainerParser`, `ContentOpfParser`, `PageMapParser`,
  `TocNavParser`, `TocNcxParser`).
- KOReader sync writes "failed" out twelve times and its three tries twice (`KOReaderSyncActivity.cpp`,
  `KOReaderSyncClient.cpp`).
- The Lyra theme copies layout and touch code of `BaseTheme` to change only the look.
- Four places have their own copy of the sequence lock in `SeqPublish.h`.
- `SdCardFont` reads the header of a font file twice, once from the card and once from flash.
- Six look-ups in a chapter's page tables open, check and read by hand (`Section.cpp`; see what #1450 leaves).
- The sleep screen writes the same four steps for every kind of picture (`SleepActivity.cpp`).

**Why it matters.** Less to read, and one place for the next fix.

**Where.** As named.

**Size and risk.** About 900 lines less in all, each line below a PR of its own.

**Next step.** Take one along when somebody works in the file anyway. Compare the covers byte by byte, and the panels by
eye.
