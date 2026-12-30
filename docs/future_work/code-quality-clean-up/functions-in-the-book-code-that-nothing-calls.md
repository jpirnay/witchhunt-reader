# Functions in the book code that nothing calls

Part of [Code quality clean-up](../code-quality-clean-up.md). Planned for: after 2.60, not picked yet.

**Open.** Names searched in `src`, `lib` and `test`:
- `CssParser`: `saveToCache()`; the cache of often used rules, which never holds anything because all users call
  `setLeanResolve(true)`; the store of rules in memory, which only host tests fill.
- `ZipFile::readFileToMemory()` and what hangs on it (`readEncryptedToMemory()`, `MemoryPrint`,
  `Epub::readItemContentsToBytes()`): host tests only. It holds a whole file in memory, which the project does not want.
- The chapter build: the parse straight from the ZIP, which cannot be reached; `BENCH_EXTRACT_PROFILE`, set nowhere; the
  search for picture files of older firmware (`evictOldVariants()`); small members of the parser.
- About 18 more functions that nothing calls, such as `drawRowsPixelwise()` and `getResidentFootprint()`, and a dozen
  used by tests only, such as `decodeFirstFrameToGrayscale()`.

**Why it matters.** Host tests that load a stylesheet into memory check a way no reader uses. The rest is only in the
way of reading.

**Where.** `lib/Epub`, mostly `CssParser.cpp`, `ZipFile.cpp`, `Section.cpp` and `ChapterHtmlSlimParser.cpp`.

**Size and risk.** About 860 lines in several PRs. Low risk.

**Next step.** Delete what has no caller, one PR for the CSS, one for the ZIP, one for the rest. Let the CSS tests go
through the way the firmware takes before the store in memory goes. Decide from which version on the search for old
picture files may go. Compare the image: most of it is dropped by the linker already.
