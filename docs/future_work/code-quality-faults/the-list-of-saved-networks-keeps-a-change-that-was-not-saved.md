# The list of saved networks keeps a change that was not saved

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: after 2.60, not picked yet.

**Open.** When the card refuses to save a new or a deleted network, the list on the screen keeps the change until the
next start. Then the old state is back. Found by reading the code (2026-12-27); not seen on a reader.

**Why it matters.** Very rare: it takes a card error.

**Where.** `WifiCredentialStore::addCredential()` and `removeCredential()` (`src/WifiCredentialStore.cpp`).

**Next step.** Undo the change when `saveToFile()` fails, as the store of the catalogs does.
