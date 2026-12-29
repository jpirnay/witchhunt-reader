# Code quality clean-up

The open items are one file each in [code-quality-clean-up/](code-quality-clean-up/). A PR that closes an item deletes
its file, and a follow-up it finds goes into a new file. Neither touches this page or this topic's row in
[README.md](README.md).

On 2026-12-27 the code was reviewed for duplicated, scattered and unused code and for missing or wrong comments, at
master `9888182fa`. Faults found on the way are in [Faults found in the code quality review](code-quality-faults.md).

## What the review found

- The code is not neglected in general: practically no commented-out code, 10 TODOs in 320,000 lines.
- Duplicated and scattered code sits in few places: the EPUB reader's screen, the chapter parser, the web server and
  `main.cpp`. Small helpers are written again in each library, because `lib/` cannot use what is in `src/`.
- The costliest pattern is state that is cleared by hand in many places, each clearing its own part. It gave the worst
  faults of the review, all in the reader's screen. The three places that caused them are therefore listed as faults,
  not here: [Faults found in the code quality review](code-quality-faults.md). The rest mostly saves reading.
- About 13,000 lines (4 %) could go, about 3,500 of them unused. This is an estimate.

## How to work on it

- One item, one PR. Nothing starts before the owner has picked it.
- A move of code changes no behaviour. Prove it: compare the assembly or the image before and after. A change that is
  meant goes into a PR of its own.
- Quote the `RAM:` and `Flash:` lines, and for code on the way of a chapter's layout or a page turn the time on the X3.
- Changes that raise `SECTION_FILE_VERSION` or `BOOK_CACHE_VERSION` go together, in one release.
- No change to the picture decoders for tidiness alone.

## Order

The three causes of faults in the reader's screen come before all of this, see [Faults found in the code quality
review](code-quality-faults.md).

1. Right after a release, while no PR on the layout is open: the version history in front of the section code, unused
   code, wrong comments and documents.
2. The test cards' `close()`: the tests are the safety net for the rest.
3. The other places that gave faults: the covers, the rows of a book's settings, the receiving of files.
4. What needs a new section version, together: HTML elements, the section file's header.
5. The other items whenever somebody works in the file.
6. Long functions last, and in the reader's screen only after those three: cutting earlier spreads the scattered state
   over more files.

## Counts to start from

For a later check in CI with the rule "may fall, never rise". `src/` and `lib/` without generated and third-party files,
master `9888182fa`. Text scripts made them, so they are good for a comparison, not as an absolute mark.

| Count | 2026-12-27 |
|---|---|
| Lines | 319,631 |
| Functions | 12,793 |
| Functions of 100 lines and more / 200 / 400 | 221 / 70 / 15 |
| Groups of functions with the same body | 107 |
| Free function names found in more than one file | 268 |
| Declarations in headers without a comment | 924 of 3,857 |

The last row is no goal in itself: a comment helps where a lock, a task or an owner matters.

## Looked at and left

- `JpegToFramebufferConverter::decodeToFramebuffer()` (641 lines): the decoders stay as they are.
- `HalPowerManager::lightSleep()` (230 lines, six jobs) and the three converters to BMP: possible, but the risk is
  higher than the gain.
