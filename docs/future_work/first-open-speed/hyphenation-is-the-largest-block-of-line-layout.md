# Hyphenation is the largest block of line layout

Part of [First-open speed](../first-open-speed.md).

**What is open.** In the X3's profile of the chapter build (2026-12-23), hyphenation took about 145 ms:
`liangBreakIndexes` 61 ms, the pattern automaton's `decodeState` 31 ms and `ParsedText::hyphenateWordAtIndex` 51 ms.
That is about 4% of the build, the largest single block in line layout.

**Not paid twice.** Counted on the host (English, the GPL's text, a 300 px measure, 1,172 lines): the hyphenator is asked
881 times, for 531 different words. Prose is laid out once a paragraph, and 35 asks (4%) repeat a word of the same
paragraph, so a memo per paragraph would save about that. 40% repeat a word of the chapter, but a memo for a chapter
grows with its text, and a licence repeats itself more than a novel does. 76% of the asks end in no hyphen.

**Where.** `ParsedText::hyphenateWordAtIndex` (`lib/Epub/Epub/ParsedText.cpp`), `liangBreakIndexes` and the serialized
pattern automaton (`lib/Epub/Epub/hyphenation/`).

**What was tried.** Words shorter than their two smallest parts are not looked up any more: 38% of the English lookups
at 300 px and 33% at 440 px, and 16% of the German. Not timed on a device.

**Next step.** What is left is the cost of one walk: for an English word 29 transitions, 233 child bytes compared (88 of
them in the root node's list) and 311 trie bytes read; for a German one 40, 350 and 492. The child lists are sorted and
scanned from their start, so a scan that stops at the first larger byte, or a binary search in the root node, would save
part of the compares. Profile the chapter build on the X3 again first.
