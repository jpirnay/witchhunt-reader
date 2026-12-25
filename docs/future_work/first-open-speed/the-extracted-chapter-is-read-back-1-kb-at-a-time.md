# The extracted chapter is read back 1 KB at a time

Part of [First-open speed](../first-open-speed.md).

**What is open.** Where a chapter is inflated to a file first (the X3 and X4 do), the parse reads that file back in
`PARSE_CHUNK_BYTES` (1 KB) pieces. Each read is a card command and a wait for the card's first byte.

**Why it matters.** In the X3's profile of the chapter build (2026-12-23) single-byte SPI transfers, mostly the CPU
polling a busy card, took about 56 ms. Fewer, larger reads mean fewer such waits. The ceiling is part of those 56 ms.

**Where.** `PARSE_CHUNK_BYTES` and the parse loop's `tempFile.read` in `lib/Epub/Epub/Section.cpp`. The chunk buffer
comes from the build arena, whose free tail also holds the word cache (16 KB on the C3s): a 4 KB chunk takes 3 KB from
it.

**What was tried.** Nothing yet. Page data is already written in whole sectors (`PAGE_WRITE_BUFFER_BYTES`, 2 KB on the
C3s, 4 KB on the PSRAM boards).

**Estimate.** Tens of milliseconds at most on the X3; not measured.

**Next step.** Try 4 KB on the X3 and check the word cache's hit counts (the `word cache:` log line) stay as they were.
