# X4 Pro: a BOE panel has not booted on our build

Part of [Panel controllers](../panel-controllers.md).

**Source:** the SDK resync of 2026-12-05 (#1027; SDK `2eab7151`, upstream `fe8d01fd`), which took Free-Ink `39ddb4db`.
The review of that resync's display commits is the
[upstream-commits review](../../superpowers/specs/2026-12-03-display-datasheet-review-upstream-commits.md); what the
merge took and what it kept ours is in SDK `2eab7151`'s message, and what the next merge must carry is in
[display-and-refresh.md](../display-and-refresh.md), "For the next SDK resync".

**Open.** `39ddb4db` detects the X4 Pro's BOE 4.28" panels from their VER ID alone: byte 2 = `0x40` is a UC8179,
`0x41` or `0x42` a UC8279 (`libs/hardware/XteinkDetect/src/XteinkDetect.cpp`, `verIdIsUc8179()`, `verIdIsUc8279()`).
It runs on every X4 and X4 Pro boot. Without it, a BOE panel whose FLG reads `00`/`FF`, or whose BUSY_N is clear right
after reset, would be driven as an SSD1677 and show nothing. BOE units have shipped since late November 2026. None
has run here: #1027 was merged without a device run, and no BOE X4 Pro is on the desk.

**Device test.** An X4 Pro with BOE glass boots, is found as an UltraChip part and paints. On any X4 Pro, the probe
still reads seven `ver` bytes after the merge (`XteinkDetect.cpp` was resolved as upstream's panel-ID promotion with
our seven-byte read): the boot log with a host attached, or Boot Diagnostics in a build with
`ENABLE_BOOT_DIAGNOSTICS_SCREEN=1` (it is compiled out by default).

**Gate.** A BOE unit here, or a user's boot log from one.

**Expected gain.** No speed. BOE X4 Pros that paint.
