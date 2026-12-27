# A book's own bookmarks are held whole while it is read

Part of [Lists that stop or are held whole](../lists-from-the-card.md). Planned for: 2.61.

**What is open.** While a book is open the reader keeps all its bookmarks in memory, with what finds each one's text
again: two blocks that grow with them, and a text of up to 512 bytes for each. A book holds 1,000 at most.

**Why it matters.** By the sizes of the two structures, 600 bookmarks ask an X3 for one block of about 17 KB and one of
about 26 KB. Without them the reader does not restart, it asks first: the book then shows none of its bookmarks, and
none made meanwhile is saved. Seen on an X3 in the test of #1390: a book with 600 short ones left 152 bytes free while
it opened, and the reader went on without that book's bookmarks.

**Where.** `BookmarkStore` (`src/BookmarkStore.h`), used by `EpubReaderActivity`, `StarAnchoring` and
`StarredPagesActivity`. The Bookmarks screen of all books no longer uses it: it changes one bookmark in the file
(`src/BookmarkEdit.h`).

**What was tried.** Nothing yet.

**Next step.** What a page turn asks is only whether this page has a bookmark: the numbers of the open chapter's
bookmarks answer that, read from the file as the chapter opens. The list of the book's bookmarks can read its rows as
the list of all books does (`GlobalBookmarkIndex::View`). What moves bookmarks after a relayout (`StarAnchoring`) goes
through them one by one and can write a new file as `BookmarkEdit` does. `bookmarks.bin` must stay version 4: 2.58
takes a higher version for no bookmarks and writes over it.
