# The login page of an open network is never offered

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: 2.60 or 2.61, not decided
yet.

**Open.** On an open Wi-Fi network with a login page (hotel, train) the reader joins and says nothing about the page.
The check for one runs only when a password was typed, and an open network has none. `README.md` lists the login as a
feature. Found by reading the code (2026-12-27); not seen on a reader.

**Why it matters.** The reader looks connected, and then nothing loads. It happens on every open network with a login
page.

**Where.** `WifiSelectionActivity::checkConnectionStatus()` (`src/activities/network/WifiSelectionActivity.cpp`):
`isNewNetwork` asks for `!enteredPassword.empty()`, so `checkCaptivePortal()` is left out. Commit 4859e2007 meant to
leave out saved networks only.

**Next step.** Run the check whenever no saved password was used, and offer to save a password only when one was typed.
Then try it on an open network with a login page and on one without.
