# Long names and notes are cut inside a character

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: after 2.60, not picked yet.

**Open.** Two texts are shortened byte by byte, so a character of more than one byte can be cut in half and shows as a
box:
- the name of the dictionary above a definition, when it is too long and not in Latin letters;
- the end of a footnote preview that is longer than its room and has no markup.

Found by reading the code (2026-12-27); not seen on a reader.

**Why it matters.** Cosmetic. The first takes several dictionaries, the second a setting that is off by default and text
without blanks.

**Where.** `DictionaryDefinitionActivity::drawHeader()` (`src/activities/reader/DictionaryDefinitionActivity.cpp`);
`finishCapture()` in `lib/Epub/Epub/FootnotePreviews.cpp`, where the branch with markup just above does it right.

**Next step.** Use `renderer.truncatedText()` for the name and the same step back for both branches of the preview.
[Small helpers are written again and again](../code-quality-clean-up/small-helpers-are-written-again-and-again.md)
proposes one function for the cut.
