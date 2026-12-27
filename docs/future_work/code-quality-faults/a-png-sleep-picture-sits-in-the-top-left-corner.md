# A PNG sleep picture sits in the top left corner

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: after 2.60, not picked yet.

**Open.** A PNG used as sleep picture that is smaller than the screen, or has another shape, is drawn in the top left
corner, with white to the right and below. A BMP is centred, and so is the PNG of Page Overlay. Found by reading the
code (2026-12-27); not seen on a reader.

**Why it matters.** Every PNG that does not have exactly the screen's size or shape, at every sleep. Sleep Screen Cover
Mode has no effect on a PNG either.

**Where.** `renderPngSleepScreen()` (`src/activities/boot_sleep/SleepActivity.cpp`) draws at 0, 0;
`SleepImagePlacement::place()` is what a BMP uses.

**Next step.** Take the place from `SleepImagePlacement::place()` for both. The saved rows hold no place, so they stay
valid. Whether a PNG is cropped as well is a question of its own.
