# UltraChip: a higher frame rate for finer gray steps

Part of [Panel controllers](../panel-controllers.md).

**Finding:** M-3 ([X3 and Murphy review](../../superpowers/specs/2026-12-03-display-datasheet-review-x3-murphy.md)).
Boards: Murphy M3 (UC8253c) and X3 (UC8179c). Unused today.

**Open.** PLL `0x09` is 50 Hz on the Murphy (UC8253c p. 26) and 80 Hz on the X3 (UC8179c p. 24). Both chips go up to
200 Hz. At 100-200 Hz, with frame counts scaled to match, gray levels would be placed 2-4× more finely at the same
B/W timing. The Murphy's gray steps today are 0, 13, 35 and 58 % per 20 ms frame.

**Why it matters.** Finer gray steps for AA text and pictures. The OTP format stores a frame rate per temperature
range (UC8253c p. 53, UC8179c p. 51), which supports choosing the PLL by temperature. The gray lab's Test 2 already
names 100 and 200 Hz as the next levers if its curve jumps inside one frame (Test 2: frame-count wedge, in the
[gray lab README](../../../tools/murphy-gray-lab/README.md)).

**Where.** The PLL writes in `libs/display/FreeInkDisplay/src/driver/` at SDK `aa0074c6`: `Uc8253MurphyDriver.cpp:178`
and `Uc8253X3Driver.cpp:168-169` (`CMD_PLL_CONTROL`, `0x09`).

**Device test.** A labelled device experiment: the lab's Test 2 ladder (1 to 16 frames of VSH on white and of VSL on
black), run at 100 and 200 Hz with frame counts scaled. On the X3, F9's 200 Hz question applies too (the UC8179c's
default TCON periods against a 200 Hz line time; filed in this folder for the UC8179).

**Gate.** Waveform timing is panel-specific (SDK change policy), so only lab results change it: the ladder at the
higher rate must place levels more finely and pass Test 2's rule (within 5 points over three runs).

**Expected gain** (M-3). Gray resolution, not speed: levels 2-4× finer at the same B/W timing.
