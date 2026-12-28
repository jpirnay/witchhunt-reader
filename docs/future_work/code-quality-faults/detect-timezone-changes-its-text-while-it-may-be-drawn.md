# Detect Timezone changes its text while it may be drawn

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: after 2.60, not picked yet.

**Open.** The screen writes its result and its text without the render lock, while the frame asked for just before may
still be drawn. Found by reading the code (2026-12-27); not seen on a reader. Weather had the same fault and is mended
(#1454).

**Why it matters.** Very rare. The effect would be an empty or half-written text for one frame, at worst a crash while a
text is replaced.

**Where.** `DetectTimezoneActivity::performDetect()` (`src/activities/settings/DetectTimezoneActivity.cpp`).

**Next step.** One function that sets state and text together under a `RenderLock`, as `WeatherActivity::showFailure()`
does.
