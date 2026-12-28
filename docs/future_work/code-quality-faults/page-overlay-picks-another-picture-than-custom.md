# Page Overlay picks another picture than Custom

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: after 2.60, not picked yet.

**Open.** With a picture in the root folder and a `sleep` folder, the sleep screen Custom shows the one in the root, as
the user guide says. Page Overlay takes the folder first, although its comment says that both choose the same way. It
also tries one picture of the folder where Custom tries three. Found by reading the code (2026-12-27), and seen on a
Murphy (2026-12-28, R387): `/sleep/weather.bmp` was drawn instead of `/sleep.png`, until the folder was moved aside.

**Why it matters.** For users of Page Overlay who have both. Two functions of the reader bring that about: **Set Sleep**
in the picture viewer writes `/sleep.bmp`, which then does not show, and the Weather screen writes `sleep/weather.bmp`
with every forecast.

**Where.** `renderOverlaySleepScreen()` and `renderCustomSleepScreen()` (`src/activities/boot_sleep/SleepActivity.cpp`).

**Next step.** Decide the order; the guide's (root first) is the proposal. Then one function that names the candidates
for both, and a line in the release notes.
