# Faults found in the code quality review

The open items are one file each in [code-quality-faults/](code-quality-faults/). A PR that fixes one deletes its file,
and a follow-up it finds goes into a new file. Neither touches this page or this topic's row in [README.md](README.md).

On 2026-12-27 the code (`src/`, `lib/`, the web pages, the tests) was reviewed for its quality, at master `9888182fa`.
The aim was duplicated, scattered and unused code; the faults here were found on the way. The clean-up itself is in
[Code quality clean-up](code-quality-clean-up.md).

**First after 2.60.** Three files here are the cause of faults in the reader's screen. They were taken for clean-up at
first; since 2026-12-28 they stand here, by the owner's decision, and come before the clean-up, in this order:
1. [The page prepared ahead is cleared by hand in ten
   places](code-quality-faults/the-page-prepared-ahead-is-cleared-by-hand-in-ten-places.md)
2. [Layout settings are put together twice](code-quality-faults/layout-settings-are-put-together-twice.md)
3. [Some jumps lead to the wrong chapter or leave traces of the old
   page](code-quality-faults/some-jumps-lead-to-the-wrong-chapter-or-leave-traces.md)

**When.** On 2026-12-28 the owner put all of them on the list for 2.61. Where a page says "the decision first", the
owner has to choose what is right before anybody changes the code.

**How sure they are.** Each was found by reading and looked up a second time in the code. None was reproduced on a
reader, and it was not checked whether somebody reported one. So the first step of a fix is a failing host test or a try
on a reader. How often a fault occurs is an estimate from the code.

**Where the others are.** The faults of that review that went into 2.60 are not listed. A fault that goes away with a
clean-up item is described in that item and has no file here. It can still be fixed on its own if the clean-up has to
wait.

**What was not read.** About half of `ParsedText.cpp`, the progressive JPEG and PNG stream decoders, the TrueType
engine's rasterizer, most of the shaping code, the flash areas, most of `HalStorage.cpp`, the web page's optimizer and
about a dozen small settings screens. That no fault is listed there says nothing about them.

**Versions.** Some fixes raise a cache version (`SECTION_FILE_VERSION`, `BOOK_CACHE_VERSION`, the library index), after
which every reader makes those files anew. Do such fixes together, in one release and with one step of the version.
