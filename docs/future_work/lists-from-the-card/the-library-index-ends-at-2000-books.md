# The library index ends at 2,000 books

Part of [Lists that stop or are held whole](../lists-from-the-card.md). Planned for: 2.61, at least the small step.

**What is open.** New and Authors list the first 2,000 books the walk finds. The header then shows `2000+`. Which books
are left out depends on the order of the folders on the card, so a book added last can be missing from New. The Books
tab lists every folder whole. An index that left books out also no longer notices books that a computer added
(`comparable()` in `src/activities/home/LibraryFreshness.cpp`): they come in with the next build, which only a change
made by the reader itself starts.

**Why it matters.** Cards with more books exist: one with 3,692 was reported in #606.

**Where.** `library::MAX_BOOKS` (`lib/LibraryIndex/LibraryFormat.h`), `LibraryBuilder::walkStep`, `LibraryJoin`,
`LibraryPublish`. The limit is the X4's lent framebuffer of 48 KB: the publish needs up to 22 bytes a book in it (44 KB
for 2,000 books), the join before it 16.

**What was tried.** Nothing beyond 2,000. [library.md](../library.md) has the times measured at the limit.

**Next step.** The smallest one first: let the walk keep the 2,000 newest books and not the first 2,000 it meets. New is
right then, whatever the card holds, and the format stays. Beyond that there are two ways:

1. On boards with PSRAM take the sort's memory from there and let the limit follow it, behind a capability check. The
   record numbers are 16 bits, which holds up to 65,535 books. The index then differs from board to board: a card moved
   from an X4 Pro to an X3 must be read there or built again (`LibraryIndexReader` refuses a file with more than
   `MAX_BOOKS`).
2. For the C3 boards a sort in parts, merged from the card. A first build takes minutes at 2,000 books already, and this
   makes it longer: measure first.
