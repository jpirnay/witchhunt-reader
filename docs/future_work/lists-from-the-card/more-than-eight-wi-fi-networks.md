# More than eight Wi-Fi networks

Part of [Lists that stop or are held whole](../lists-from-the-card.md). Planned for: 2.61.

**What is open.** The reader keeps the passwords of 8 networks. For a ninth it says that the list is full (since 2.60;
before, it asked "Save password?" and kept nothing).

**Why it matters.** People who travel reach 8, and then have to forget a network to keep another.

**Where.** `WifiCredentialStore::MAX_NETWORKS` (`src/WifiCredentialStore.h`), `hasRoomFor()`,
`JsonSettingsIO::loadWifi()`, which drops every entry of `wifi.json` past the eighth. `loadOpds()` does the same with
the catalogs (`OpdsServerStore::MAX_SERVERS`).

**What was tried.** Nothing beyond the message.

**Next step.** Raising the number alone is a trap: a reader that goes back to 2.60 or older reads 8 networks and writes
the file without the rest at its next save. Keep the ninth and later ones in a second file that an older firmware does
not know, and find a scanned network's password by one pass over both files, so that no list is held. The catalogs can
follow the same way.
