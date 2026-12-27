# Our font catalog is held in one block

Part of [Lists that stop or are held whole](../lists-from-the-card.md). Planned for: when the catalog grows, no release
set.

**What is open.** The Font Manager holds the catalog of fonts to download in one block of memory, about 8 KB today. A
catalog several times as long would not find such a block on an X3 or X4 with Wi-Fi up, and the Font Manager would say
that memory is low.

**Why it matters.** Not today: the catalog is ours, so its length is in our hands.

**Where.** `FontCatalog` (`src/util/FontCatalog.*`), filled by `FontManifestReader`; `FontDownloadActivity`.

**What was tried.** The manifest is read a piece at a time already; only the result is one block.

**Next step.** Before the catalog is made much longer: keep the manifest on the card while the screen is open and only
each family's place in it in memory, and read the rows on screen.
