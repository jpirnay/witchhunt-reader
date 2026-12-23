# Hyphenation is the largest block of line layout

Part of [First-open speed](../first-open-speed.md).

**What is open.** In the X3's profile of the chapter build (2026-12-23), hyphenation took about 145 ms:
`liangBreakIndexes` 61 ms, the pattern automaton's `decodeState` 31 ms and `ParsedText::hyphenateWordAtIndex` 51 ms.
That is about 4% of the build, the largest single block in line layout.

**Why it matters.** It may be paid more than once per word. `ParsedText` can lay a paragraph out in more than one pass
(`runLayoutPass`, a `preserveSource` pass restores the words), and a word near a line end can be hyphenated in each.
If that happens often, remembering a word's break points for the rest of the paragraph would remove most of the
repeat.

**Where.** `ParsedText::hyphenateWordAtIndex` and `ParsedText::runLayoutPass` (`lib/Epub/Epub/ParsedText.cpp`),
`liangBreakIndexes` and the serialized pattern automaton (`lib/Epub/Epub/hyphenation/`).

**What was tried.** Nothing yet.

**Estimate.** Unknown until counted. If words are hyphenated again across passes, perhaps 50–100 ms a chapter on the
X3; if each word is hyphenated once, the automaton's own speed is all that is left.

**Next step.** Count calls to `hyphenateWordAtIndex` and distinct words hyphenated for the test chapter (a host test of
the chapter is enough). Then decide between a per-paragraph memo of break points and a faster pattern lookup.
