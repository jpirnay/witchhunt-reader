# The update screen can stay on "Checking"

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: after 2.60, not picked yet.

**Open.** When Wi-Fi is already on and the check for an update fails, nothing asks for a new frame. "Checking" stays
until a key is pressed. Back works. Found by reading the code (2026-12-27); not seen on a reader.

**Why it matters.** Very rare: mostly Wi-Fi is joined first, and then the frame comes by itself.

**Where.** `OtaUpdateActivity::onWifiSelectionComplete()` (`src/activities/settings/OtaUpdateActivity.cpp`).

**Next step.** Add `requestUpdate()` after `FAILED` is set.
