# UltraChip: reset timing on the UC8179 and the EEGO A4

Part of [Panel controllers](../panel-controllers.md).

**Findings:** F7 for the UC8179, and the A4's reset from F10
([UC8179c review](../../superpowers/specs/2026-12-03-display-datasheet-review-uc8179.md)). The X3's `reset(50)` is the
plan's Task 11 and the Murphy's per-refresh settle its Task 10; neither is filed here.

**Open.**

- **UC8179.** `bus.reset(50)` holds 10 ms high, 10 ms low and 10 ms high, then waits 50 ms
  (`bus/EpdBus.cpp:222-230`): 80 ms where the sheet asks for about 1 ms. "The minimal width of RST_N=low is 50us"
  (p. 6); "After RST_N rising, the waiting time for internal initial processing, greater than 1mS, is necessary"
  (p. 43). It is called in `begin()` (`Uc8179Driver.cpp:254`), on entry to and exit from direct gray (`:203`,
  `:233`), and after each table frame with registers (`:998`), which is twice per 16-level image. The firmware never
  reaches direct gray (F8).
- **EEGO A4 (UC8279C, experimental).** Its reset costs 130 ms (`Uc8279cA4Driver.cpp:57-62`) and runs on every return
  from gray to B/W (`:247-250`). It does not use the bus's reset because, its comment says (`:55`), the generic 2 ms
  low pulse is too short; `EpdBus::reset()` now holds 10 ms low (`EpdBus.cpp:224-225`). There is no UC8279C sheet,
  so this is sibling-sheet inference.

Paths are under `libs/display/FreeInkDisplay/src/` at SDK `aa0074c6`.

**Test first.** The probe's notes say the ID readback wanted a longer pulse
(`libs/hardware/XteinkDetect/src/XteinkDetect.cpp:139-141`). The argument of `reset()` sets only the final wait; the
three 10 ms phases are fixed in `EpdBus.cpp`, so a 1 ms low pulse needs a bus change.

**Device test** (F7). Use a 1 ms low pulse and a 2 ms settle over 100 wake cycles, and check the first paint each
time. The review gives no test for the A4. The same 100-wake check plus 20 returns from gray to B/W would be the
equivalent; no A4 has run here ([experimental-boards.md](../experimental-boards.md)).

**Gate.** 100 clean first paints in a row on a UC8179 unit (an X4 Pro, or a C3 X4 whose boot log says
`promoted SSD1677 -> UC8179`). For the A4, first a unit to run it on.

**Expected gain** (F7, computed): about 75 ms per wake from deep sleep and about 150 ms per 16-level image on the
UC8179. On the A4, up to the 130 ms of each return from gray.
