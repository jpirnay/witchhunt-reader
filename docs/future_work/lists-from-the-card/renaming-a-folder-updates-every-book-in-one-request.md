# Renaming a folder updates every book in one request

Part of [Lists that stop or are held whole](../lists-from-the-card.md). Planned for: 2.61.

**What is open.** When a folder is renamed or moved on the web page or over WebDAV, the reader takes the cache, place
and bookmarks of every book inside along before it answers.

**Why it matters.** With hundreds of books the browser may give up while the reader is still at work, and shows an error
for a rename that then succeeds. Nobody has reported it, and the time for a book was not measured.

**Where.** `BookRelocation::folderMoved()` (`src/BookRelocation.cpp`), called from the web server's and WebDAV's rename
and move.

**What was tried.** Nothing yet. Found by reading.

**Next step.** Measure a folder of 200 books that have been opened. Then work in slices as the folder delete does:
answer 202, and let the page ask again until it is done. A cut in the middle must be able to go on: the list of what is
left is the folder itself. A WebDAV client cannot ask again; for it the time stays.
