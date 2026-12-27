# Reading statistics keep 100 books

Part of [Lists that stop or are held whole](../lists-from-the-card.md). Planned for: 2.61, the decision first.

**What is open.** The statistics hold 100 books, 60 days a book and 400 days in all. With the 101st book the least
recently read one goes, with its history; only the log says so. The totals keep what it had added.

**Why it matters.** Someone who reads two books a week reaches 100 in a year and then loses the first book's page, its
finish date and its days without a word.

**Where.** `kMaxBooks`, `kMaxBookDays`, `kMaxGlobalDays` (`src/ReadingStats.h`). The file has one slot of 1,024 bytes a
book and a directory of 36 bytes a book, copied on write ([the design](../../design/reading-stats-slot-file.md), which
left the numbers alone on purpose).

**What was tried.** Nothing yet.

**Decide first.** Whether the list should grow, or whether the oldest book's history may go as long as the reader is
told. A file twice as long is 100 KB more on the card; the cost is the directory, read and written whole with each save
(3.6 KB for 100 books), and the time of the web dashboard, which reads every slot (about 0.3 s for 100 books).

**Next step, if it should grow.** A directory read in parts, or 250 books with the directory in pages, as a new version
of the file with the present one read once. If not: a line in the statistics saying that the oldest book is left out from
the 101st on.
