# Small helpers are written again and again

Part of [Code quality clean-up](../code-quality-clean-up.md). Planned for: after 2.60, not picked yet.

**Open.** Reading and writing numbers byte by byte, the FNV-1a hash, CRC-32, the tests for blanks and letters, and
stepping and cutting in UTF-8 text are written again in about 60 places. `lib/` cannot use what is in `src/`, so each
library made its own.

**Why it matters.** The copies differ in small things, such as what counts as a blank, and faults come from that.

**Where.** For example `SdCardFont.cpp`, `LangPack.cpp`, `HyphenationStore.cpp`, `ZipFile.cpp`, `FileIndex.cpp`,
`CacheKeys.cpp`, `HebrewShaper.cpp`, `LibraryKeys.cpp`, `BidiLine.cpp`.

**Size and risk.** About 600 lines less, one family a PR. Low risk with a test that fixes the stored values.

**Next step.** **First mark the odd values.** The 64-bit FNV start value in `lib/FileIndex/FileIndex.cpp` and
`lib/CacheCipher/CacheKeys.cpp`, 1469598103934665603, is one digit short of the standard's. It must stay: folder indexes
and the caches of protected books are found by it. Say so in a comment there. Then one small header for each family
under `lib/`, with a host test that fixes the values that are stored on the card, and replace the equal copies first.
Some copies differ on purpose and stay apart: KOReader sync's count of visible characters, the strict decoder of the
serial line, `FootnoteShape`.
