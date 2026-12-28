# A line after a floated picture stays narrow on the next page

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: after 2.60, not picked yet.

**Open (R396).** Where a page ends beside a floated picture, the next line of the paragraph is still broken for the
narrow column but drawn at the top of the next page, where there is no picture. The line stops in the middle of the
page, and the text goes on at full width in the line below. No text is lost.

**Why it matters.** It looks like the end of a paragraph. It needs a picture whose lower edge is close to the end of
the page, so it is rare.

**How to see it.** On the X3 (2026-12-28, master `1aec68062`): *Alice's Adventures in Wonderland*
([Project Gutenberg 28885](https://www.gutenberg.org/ebooks/28885)), Chapter II, pages 4 and 5 of 20. Noto Sans 14 pt,
line spacing 100 %, margins 5, justified, hyphenation and Embedded Style on. Page 5 starts with "a large fan in the
other:" and nothing after it. With a line spacing of 110 % the page breaks elsewhere and the line is right.

**Where.** Cause not looked for.

**Next step.** A host test with a floated picture that ends within one line of the end of the page.
