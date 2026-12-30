# The font menus offer 128 families

Part of [Lists that stop or are held whole](../lists-from-the-card.md). Planned for: 2.61.

**What is open.** The menus offer the first 128 font families of the card, by name. The font picker says so in its last
row, the Backup Font list and the reader's quick bar do not. The names are all that is held (about 0.4 KB for 23
families); a family with its sizes and files is read by its name when it is wanted, one at a time.

**Why it matters.** Rare: it takes a whole collection copied to the card. A font chosen earlier whose name is no longer
among the first 128 is still drawn, but Settings and the picker mark the built-in font as the chosen one (found by
reading the code).

**Where.** `Names`, `readNamesLocked()` and `MAX_SD_FAMILIES` in `lib/EpdFont/SdCardFontRegistry.*`; `nameCount()`
returns a `uint8_t`. `familyOption()` in `src/SdCardFontSystem.cpp` for the font that is marked.

**What was tried.** Before 2.60 the families were read into one list with their files and then cut; by calculation an X3
restarted at about 110 families, or at about 500 `.ttf` files in one folder. #1391 reads the folders one at a time and
ended the list where 16 KB of heap were left. That list, which only the font picker still used, is gone.

**Next step.** An index of the names in a file on the card, sorted, read by window as `FileIndex` does for a folder. The
settings row and the reader menu then take a name by its position, the font picker a window.
