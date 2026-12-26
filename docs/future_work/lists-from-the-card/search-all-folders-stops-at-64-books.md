# Search all folders stops at 64 books

Part of [Lists that stop or are held whole](../lists-from-the-card.md).

**What is open.** A card-wide search ends at its 64th match. The Library's header then shows `64+`, but the books beyond
cannot be reached except by a longer query or by searching from a folder further down.

**Why it matters.** On a card of a few hundred books a short query (an author's surname in the filenames, a series)
passes 64.

**Where.** `FileBrowserModel::searchEverywhere` and `MAX_DEEP_RESULTS` (`src/activities/home/FileBrowserModel.h`). The
matches are paths in a `std::vector<std::string>`, kept while the results are on screen. The walk itself holds one open
folder per level and nothing per folder.

**What was tried.** Nothing yet. A higher number alone costs the heap of an X3 a path per match, in as many small blocks.

**Next step.** Write each match to a file under `/.crosspoint/` as the walk finds it and read a window of 16 rows, as
the recent books do. Three things depend on the list being in memory today: `findEntry()` looks a row up by its name, a
book deleted or moved from the results changes its row, and the walk runs under the render lock with the "Searching"
message up, which a walk that shows its first matches early would have to give up. Remove the file when the search ends
and at the next boot.
