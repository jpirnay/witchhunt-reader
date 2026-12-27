# A page that cannot be read says "Empty chapter"

Part of [Memory and parsing](../memory-and-parsing.md). Planned for: 2.61.

**Open.** When a page cannot be read from the card, not even after its chapter was laid out anew, the screen says "Empty
chapter". The chapter is not empty: the card gave an error, or there was no memory for the page.

**Why it matters.** Rare, but the text sends the reader to the book for a fault that is not there. A chapter the card does
not take at all says "SD card error" since #1393.

**Where.** The third stage after a failed page in `EpubReaderActivity::renderNormalPass()` ("unreadable after rebuild"),
which draws `STR_EMPTY_CHAPTER`.

**Next step.** Let the read of a page say why it failed, card or memory, and show a text for each. See also
[thousands of contents entries into one file](thousands-of-contents-entries-into-one-file-say-empty-chapter.md), the same
words for want of memory.
