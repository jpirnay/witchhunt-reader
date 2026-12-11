# Murphy: drop the reset before each refresh

Part of [Panel controllers](../panel-controllers.md).

**Finding:** M-1, step 2 ([X3 and Murphy review](../../superpowers/specs/2026-12-03-display-datasheet-review-x3-murphy.md)).
Board: Murphy M3 (UC8253c). Step 1 is done: the plan's Task 10 kept the reset and cut its 200 ms settle to 0 (SDK
`cd07fcad`, freeink-sdk #13, in the pinned SDK).

**Open.** Whether the Murphy can skip the hardware reset itself before each refresh, not only the settle after it,
without the half-latch coming back.

**Why it is there.** The comment at `Uc8253MurphyDriver.cpp:215-220` gives a device-observed reason: "The UC8253
retains LUT/RAM state between refreshes, and reusing it leaves pixels half-latched (the previous frame bleeds through
/ flashes without settling)." The sheet asks for a 50 µs low pulse (p. 6) and more than 1 ms after it (p. 44), and
keeps registers and SRAM until VDD goes off (p. 18, p. 14). The gray lab found that a refresh leaves DTM1 and DTM2 trading
roles until the next reset, and that this may be why the manufacturer asks for a reset before every refresh (the
`t5` runs in the [camera lab README](../../../tools/camera-lab/README.md)). The gray nudge already skips the reset
when the controller is warm, and swaps the planes (`:349-360`; Free-Ink 53d58b62).

**Where.** `libs/display/FreeInkDisplay/src/driver/Uc8253MurphyDriver.cpp` at SDK `e04f5f6b`: reset, init and PON
before each refresh, the resets at `:226`, `:307` and `:362`. Since step 1 each is `bus.reset(kRefreshResetSettleMs)`
with the settle at 0 (`:45`), which leaves the reset's own 30 ms (`bus/EpdBus.cpp`). `begin()` (`:197`) keeps its
reset and its 200 ms settle.

**Device test** (M-1). A t5-style lab run comparing warm and cold FAST over 20 pages.
Then 20 FAST turns cold (just after wake), 20 warm, and 5 gray pages. On each, look for the half-latch: the previous
frame bleeding through, or a flash that does not settle. Record the FAST wait times. Without the reset, the planes'
roles trade on each refresh (M-2, filed in this folder): handle that before trusting a FAST.

**Gate.** No half-latch in any run. If it shows, keep the reset and record the run here.

**Expected gain** (M-1). The review put a FAST at 720 ms, of which the waveform is 23 frames at 50 Hz, 460 ms, and
expected about 60 ms from this step once the settle cut had taken 200 ms. The settle cut measured on the Murphy
(2026-12-04, freeink-sdk #13): key to page 830 → 630 ms as the median of 20 turns, the refresh wait itself 444 ms
before and after; 20 turns, 5 sleep and wake cycles and 5 picture pages showed no bleed-through. What the reset, init
and PON still cost has not been measured. The lab's gray nudge went from 590 to 330 ms with its reset dropped.
