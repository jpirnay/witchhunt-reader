# Long text without spaces is collected before it is split

Part of [Memory and parsing](../memory-and-parsing.md). Planned for: 2.61.

**Open.** A long paragraph is laid out in parts, and the part ends after a number of words. Text without spaces that is
not Chinese or Japanese (a long string of characters, some scripts of South-East Asia) comes as pieces of the longest
word the parser takes, so up to 23 KB collect before the first split. With little memory free that ends in a restart.

**Why it matters.** Rare, and no known book does it. How much is free at that moment decides.

**Where.** `ChapterHtmlSlimParser::splitThreshold()` and `splitThresholdAfter()`, which count words only;
`MAX_WORD_SIZE`.

**Next step.** Count the bytes collected as well, and split at whichever limit comes first. Compare the layout of the
test books before and after: a split in another place must not move a line.
