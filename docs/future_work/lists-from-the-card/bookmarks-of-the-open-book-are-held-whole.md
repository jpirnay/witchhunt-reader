# The bookmarks of the open book are held whole

Part of [Lists that stop or are held whole](../lists-from-the-card.md). Planned for: 2.61.

**What is open.** While a book is open, `BookmarkStore` holds every one of its bookmarks: chapter, page, name, and the
text and XPath each is anchored to, most of them blocks of their own on the heap. A book holds 1,000 at most.

**Why it matters.** Nothing shows today. A book with many named bookmarks takes that memory from the open reader on an
X3 or X4 for as long as it is open. How much, and from how many bookmarks on it matters, was not measured.

**Where.** `bookmarks` and `anchors` in `src/BookmarkStore.h`; the users of `getAll()`: `StarredPagesActivity`,
`StarAnchoring`, `TxtStateMigration`, `GlobalBookmarkIndex`, `GlobalBookmarksActivity`.

**What was tried.** Nothing yet. Found by reading.

**Next step.** Keep only each record's place in `bookmarks.bin`, its chapter and its page, and read names, texts and
XPaths for the rows on screen. `StarAnchoring` then settles one chapter at a time. The file must stay version 4: 2.58
takes a higher version for no bookmarks and writes over it.
