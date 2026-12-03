# Murphy: one plane per warm FAST

Part of [Panel controllers](../panel-controllers.md).

**Finding:** M-2 ([X3 and Murphy review](../../superpowers/specs/2026-12-03-display-datasheet-review-x3-murphy.md)).
Board: Murphy M3 (UC8253c). Plausible, untested.

**Open.** Whether the Murphy's DTM1 and DTM2 "trading roles" after a refresh is the chip's own NEW/OLD swap. The
UC8253c has no N2OCP bit (p. 29), and the sheet is silent on how OLD gets the frame that was shown. The gray lab's
table, where only the (0,1) and (1,0) selectors swap, is exactly a NEW/OLD exchange (the `t5` runs in the
[gray lab README](../../../tools/murphy-gray-lab/README.md)). If so:

- a warm FAST needs one plane upload and no `prev`;
- the trade toggles on each refresh, rather than lasting "until the next reset". That was never tested past one warm
  refresh.

A warm FAST is one without the reset before it. Today every refresh resets and re-inits first (M-1; the plan's Task
10 keeps the reset, and dropping it is filed in this folder). The lab's `t5 warm` runs skipped that reset.

**Where.** `libs/display/FreeInkDisplay/src/driver/Uc8253MurphyDriver.cpp` at SDK `aa0074c6`: `:349-355`, the comment
"a refresh leaves DTM1 and DTM2 trading roles until the next reset" and the `_rolesTraded` swap the gray nudge uses;
`:230` and `:248`, where FAST takes `prev`.

**Device test** (M-2):

1. Cold FAST of image A.
2. Warm-write only image B to DTM1, then DRF.
3. Then three warm refreshes in a row.

**Gate.** B appears cleanly in step 2, and each of the three warm refreshes lands its new image with no trace of the
one before. It needs the reset dropped first.

**Expected gain** (M-2): 12,480 B less per FAST, which is 25 ms at 4 MHz, plus the rotation loop. FAST would also
work without the secondary buffer.
