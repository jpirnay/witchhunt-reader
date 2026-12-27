# Folders of thousands of files are slow

Part of [Lists that stop or are held whole](../lists-from-the-card.md). Planned for: 2.61.

**What is open.** A folder of any size is listed whole and held in little memory. The time grows, though: by calculation
10,000 files take about 8 s to check after each start and about a minute to sort after each change. The filter goes
through all of them and shows no "Searching".

**Why it matters.** Folders of 300 to 1,000 files are common, 10,000 are rare.

**Where.** `FileIndex` (`lib/FileIndex/`), `FileBrowserModel` (`src/activities/home/FileBrowserModel.*`).

**What was tried.** Nothing yet. The times are calculated from the cost of an entry, not measured at that size.

**Next step.** First the small part: the filter shows "Searching" where it takes longer than about half a second, as the
search in all folders does. Then measure 2,000 and 10,000 files on an X3. If the sort after a change matters, put a
single new, renamed or deleted entry into the index instead of building it again.
