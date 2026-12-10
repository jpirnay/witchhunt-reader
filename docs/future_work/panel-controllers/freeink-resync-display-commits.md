# Free-Ink display commits for the next SDK resync

Part of [Panel controllers](../panel-controllers.md).

**Source:** [upstream-commits review](../../superpowers/specs/2026-12-03-display-datasheet-review-upstream-commits.md),
witchhunt `aa0074c6` against upstream `fe8d01fd`, 2026-12-03. A resync merges upstream into `witchhunt` and never
rebases. The other hazards for the next resync (Free-Ink #196 and #80) are in
[display-and-refresh.md](../display-and-refresh.md), "For the next SDK resync".

**Done / Closed.** All 7 commits evaluated below were merged in `freeink-sdk` `2eab7151` and pinned in PR #1027 (all
are ancestors of the pinned SDK `e04f5f6b`). The notes below are kept as the historical record of what that resync
adopted and kept overridden.

**Adopt.**

- **39ddb4db** (2026-11-27): detects the X4 Pro's BOE 4.28" panels from their VER ID alone. It runs on every X4 and
  X4 Pro boot (`probeDisplayController` runs for every non-X3 Xteink board). Preventive: without it, a BOE panel whose
  FLG reads `00`/`FF`, or whose BUSY_N is clear right after reset, would be driven as an SSD1677 and show nothing; it
  names no failed unit. BOE units have shipped since late November 2026. It touches
  `libs/hardware/XteinkDetect/src/XteinkDetect.cpp`, as this branch's seven-byte revision read (SDK `8ad9e60f`) does,
  so expect a conflict. The commit still calls byte 2 LUT_VER; on the UC8179c it is PROD_REV[7:0] (p. 32).
- **5cc4da3c** (2026-12-03): picks the UC8279 text bank by variant (QY only for `0x02`/`0x03`, ZHX otherwise), and
  reverts ffbb9a24's UC8179 hold-gray. Not reached by our firmware; required before anyone enables upstream's one-pass
  text on the UC8279.
- **fe8d01fd** (2026-11-30): removes the gray window refresh from the UC8179 and UC8279 X4 drivers, because grays
  outside the rectangle faded on a device. Before the resync, witchhunt's UC8279 still had it (`Uc8279X4Driver.cpp:719-722`); our
  firmware makes no gray-window call.
- **e06a010f + 52287edb** (2026-12-01): the SSD1677's text AA defers its RED restore. Not reached (it starts from the
  Overlay gray session, which our firmware never opens); adopt for parity.

**Do not adopt.**

- **ffbb9a24** (2026-12-02): holds gray pixels across page turns on X4 panels, and makes the first FAST after a text
  page a HALF. Its UC8179 half was reverted the next day (5cc4da3c). Not reached. A merge brings in what is left of
  it, so the resync either reverts it or records that it stays unreached.
- **c27da30d** (already in witchhunt): upstream's "diagnostic rollback" of our X3 driver, overridden in witchhunt
  (`Uc8253X3Driver.cpp:196`, `:213`, `:698`). Keep the overrides through the merge.

**Ported, not merged as is.** c0d0c5d5 + 260213d9: the deferred DTM1 restore on the X4 Pro's UC8179 text path. Our
text path is our own, so the plan's Task 6 ports the idea.

**Outside this topic.** 74a36eff (2026-12-03): Picco AW32001 charger status. Not a display change; adopt.

**Device test.** 39ddb4db: an X4 Pro with BOE glass boots, is found as an UltraChip part and paints. After the
conflict is resolved, the probe still reads seven `ver` bytes on an X4 Pro: the boot log with a host attached, or
Boot Diagnostics in a build with `ENABLE_BOOT_DIAGNOSTICS_SCREEN=1` (it is compiled out by default).

**Gate.** Carried in the PR #1027 resync; hardware verification of `39ddb4db` on an X4 Pro with BOE glass still awaits a BOE unit.

**Expected gain.** No speed. BOE X4 Pros that paint, and parity with upstream.
