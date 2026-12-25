# The X4's UC8279 driver still blocks through a clean page

Part of [First-open speed](../first-open-speed.md).

**What is open.** `Uc8279X4Driver::displayGrayFrameStart()` shows a clean (non-FAST) one-pass page with a blocking
`display()` and only then starts its gray. A chapter build behind that page stands still for the clean waveform. The
UC8179 (X4 Classic) and the UC8279C (EEGO A4) drivers had the same step and no longer do.

**Which boards.** The X4 Pro and the X4 Classic from batches with a UC8279 panel, with Text Anti-Aliasing set to
`Fast`. Not the X4 with that panel: one-pass text here needs PSRAM (`supportsOnePassText()`).

**Why it matters.** On the X4 Classic the deferral took a first open's chapter from 3.79-4.04 to 1.80-1.97 s, on the
EEGO A4 from 2.93 to 2.11-2.13 s (2026-12-24).

**Where.** `freeink-sdk/libs/display/FreeInkDisplay/src/driver/Uc8279X4Driver.cpp`. The models are
`Uc8179Driver::displayFinish()` and `Uc8279cA4Driver::startNextWaveform()`.

**What was tried.** Nothing on this driver.

**Estimate.** Unknown: not measured.

**Next step.** The deferral, with the driver's host tests and the simulator; then a run by someone who has such a unit.
The bench units here have other panels.
