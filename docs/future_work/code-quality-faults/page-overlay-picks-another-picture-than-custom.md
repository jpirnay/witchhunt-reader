# Page Overlay picks another picture than Custom

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: after 2.60, not picked yet.

**Open.** With a picture in the root folder and a `sleep` folder, the sleep screen Custom shows the one in the root, as
the user guide says. Page Overlay takes the folder first, although its comment says that both choose the same way. It
also tries one picture of the folder where Custom tries three. Found by reading the code (2026-12-27); not seen on a
reader.

**Why it matters.** Only for users of Page Overlay who have both.

**Where.** `renderOverlaySleepScreen()` and `renderCustomSleepScreen()` (`src/activities/boot_sleep/SleepActivity.cpp`).

**Next step.** Decide the order; the guide's (root first) is the proposal. Then one function that names the candidates
for both, and a line in the release notes.
