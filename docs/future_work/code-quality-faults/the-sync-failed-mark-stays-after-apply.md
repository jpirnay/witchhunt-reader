# The "sync failed" mark stays after Apply

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: after 2.60, not picked yet.

**Open.** When a sync failed earlier and the reader then takes the server's place with Apply, the status bar goes on
showing the failed sync, and the next sleep may join Wi-Fi to send the server its own place. Found by reading the code
(2026-12-27); not seen on a reader.

**Why it matters.** Every Apply after a failed sync, on readers that sync in the background. Little harm.

**Where.** `KOReaderSyncActivity::loop()` (`src/activities/reader/KOReaderSyncActivity.cpp`), the choice in the
comparison. The other ways to take the server's place call `AUTOSYNC_STATE.markSynced()`.

**Next step.** Call it in one function that all the ways use.
