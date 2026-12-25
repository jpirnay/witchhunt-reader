# The build through the gray waveform is X3-only

Part of [First-open speed](../first-open-speed.md).

**What is open.** SDK #60 and #1217 let the X3's chapter build run while the panel does its 200 ms settle and its gray
waveform (`PanelDriver::settlingAfterWaveform`, `displayGrayStart`, the facade's `displayGrayBufferAsync`). On the X3
this saved about 430 ms of a cold chapter build. No other board has it.

**Why it matters.** The settle is X3-only: no other driver waits after its waveform. The gray split could be written for
the SSD1677 (X4, Picco), the X4's UC8279 and the EEGO A4's UC8279C drivers. It pays only where the build actually waits
on the gray pass: on the X4 when the build borrows the secondary framebuffer, and on the PSRAM boards in Two-Pass mode.

**Where.** The drivers' `displayGray` paths in the SDK (`freeink-sdk/libs/display/FreeInkDisplay/src/driver/`) and the
app's build-during-refresh rules (`src/activities/reader/BuildDuringRefresh.h`).

**What was tried.** Nothing on other boards.

**Estimate.** Unknown: not measured on any of them.

**Next step.** On the X4, log how long a cold chapter build waits on page 1's gray pass. Write the split only for a
board where that wait is long.
