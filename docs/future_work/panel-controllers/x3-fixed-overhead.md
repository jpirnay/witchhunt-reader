# X3: 120-140 ms per refresh that the sheet does not explain

Part of [Panel controllers](../panel-controllers.md).

**Finding:** X-4, its open part ([X3 and Murphy review](../../superpowers/specs/2026-12-03-display-datasheet-review-x3-murphy.md)).
X-4's other part, calendula-os #215's CDI change, is on the topic page's "Not to do". Board: the X3 (UC8179c).

**Open.** The X3 has a fixed overhead of about 120-140 ms per refresh that the UC8179c sheet does not explain: its
two tail frames are 25 ms. The Murphy has no such residue. The review's frame figures: a slope of 12.6 ms per frame,
which means 80 Hz (FAST: 19 frames, 382 ms, 21 frames and 408 ms since 2026-12-13; one-pass: 24 frames, 445 ms).

**Why it matters.** It is paid on every refresh, page turns included. Nobody knows what it is, or whether the host
controls any of it.

**Measured since.** The 2026-12-03 run at 20 MHz (in this folder's SPI clock item) found the same waits: BUSY
382-383 ms for a plain FAST, and a median 446 ms for a one-pass AA page.

**Where.** `libs/display/FreeInkDisplay/src/driver/Uc8253X3Driver.cpp`: the refresh wait, logged as `X3_DRF_fast`,
`X3_DRF_onepass`, `X3_DRF_half` and `X3_DRF_full`; the PLL write (`0x09`, `:168-169` at SDK `aa0074c6`).

**Device test** (X-4). A logic analyser on BUSY and on a source line.

**Gate.** A cause found on the trace that the host can change. Until then there is nothing to change.

**Expected gain.** Unknown; at most the 120-140 ms per refresh.
