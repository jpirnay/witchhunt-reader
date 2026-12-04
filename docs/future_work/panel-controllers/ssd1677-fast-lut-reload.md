# SSD1677: the temperature and LUT reload on every FAST

Part of [Panel controllers](../panel-controllers.md).

**Finding:** S1677-02 ([Solomon review](../../superpowers/specs/2026-12-03-display-datasheet-review-solomon.md)).
Boards: the X4, and the SSD1677 units of the X4 Pro and X4 Classic.

**Open.**

1. How long a FAST takes with `0x22` = `0xFC` (today's), `0xDC`, `0xCC` and `0x1C`.
2. Whether the opt-in shortcut runs on a stale forced 90 °C after a HALF.
3. Why `FREEINK_X4_FAST_DU_SHORTCUT` ghosted upstream.

**Why it matters.** The sheet loads the waveform LUT once ("Load waveform LUT ... by Command 0x22, 0x20 or by MCU,
Wait BUSY Low"), then drives the panel (P 41/47). The default path redoes the sensor read, the OTP search and the LUT
load on every page (`0xFC`). Between two FASTs with no HALF, FULL or gray pass in between, the LUT register already
holds the mode-2 set, so `0xCC` (or `0x0C` on live rails) should be enough; `0xDC` keeps the LUT load and drops only
the sensor read. The loaded set is 112 bytes, gate, source and VCOM levels included (P 17/47).

The sheet lists twelve `0x22` values, not their bits (P 28/47). The reviewer read one bit per stage from them (`0x20`
load temperature, `0x10` load LUT, `0x08` display mode 2, ...). `0xFC`, `0xDC`, `0xCC` and `0x1C` are not in the list,
so every statement here about what they do is that inference.

**The stale 90 °C.** `0x1A = 0x5A` forces 90 °C (`0x5A0` / 16: P 26/47, P 18/47), so HALF runs the OTP mode-1
waveform chosen for 90 °C. In the shortcut path HALF is `0xD4` (no temperature load) and FAST is `0x1C` (LUT load, no
temperature); only FULL (`0x34`) senses again. An X4 starts every wake with a HALF (`:956-963`), so every FAST after
it would pick the mode-2 waveform for 90 °C at room temperature until a FULL runs. A hot-range waveform is normally
the shortest, which would explain both the saving and the ghosting reported upstream, with no fault in `0x1C` itself.
This is an inference. Weak support for the caution about `0x1C`: Free-Ink 905fa80f (OnePage, not our board) cites a
vendor reference that uses `0xFC` on every partial
([upstream-commits review](../../superpowers/specs/2026-12-03-display-datasheet-review-upstream-commits.md)).
`restoreInternalTemperature` (`:623-626`) writes `0x18 = 0x80`, which selects the sensor but
does not read it.

**Where.** `libs/display/FreeInkDisplay/src/driver/Ssd1677Driver.cpp` at SDK `aa0074c6`:

- `:91-95`: HALF temperature `0x5A`, FULL `0xF7`, FAST `0xFC`, HALF `0xD7`.
- `:696-699`, `:756-758`: HALF writes `0x1A = 0x5A`.
- `:753-754`: shortcut FULL `0x34`; `:769-770`: shortcut FAST `0x1C`.
- `:385-404`: the shortcut, with its "~85 ms/refresh win" and the "ghosting / blotching reports on some panels".
- The flags: `FREEINK_X4_FAST_DU_SHORTCUT` for the C3 X4 (off in `platformio.ini`) and
  `FREEINK_X4PRO_FAST_DU_SHORTCUT`, whose item is in [boards-and-touch.md](../boards-and-touch.md). The SDK's account:
  `docs/deferred-refresh-migration.md`, "X4 fast-DU shortcut is now opt-in".

**Device test** (X4, serial log, no scope needed; from S1677-02):

1. After a FULL, time BUSY for FAST with `0xFC`, `0xDC`, `0xCC` and `0x1C`.
2. Run a HALF, then time `0x1C` again. If the post-HALF `0x1C` is shorter than the post-FULL one, the stale 90 °C is
   proven.
3. Then run a long reading session with "`0xCC`, plus `0xFC` every 5 minutes and after any other waveform", and watch
   for ghosting.

**Gate.** This changes which stored waveform runs, not its timing, so under the SDK's change policy it is a device
experiment only. A change needs step 3 to stay clean over long sessions and across temperatures, the condition the
SDK's doc sets for the shortcut. Reloading with `0xFC` every few minutes covers drift without a host reading. A reload
only when the temperature moved would need the temperature read (`0x1B`, P 26/47), which no driver uses (S1677-07).

**Expected gain.** Up to the ~85 ms per page turn the SDK quotes for `0x1C` (`docs/deferred-refresh-migration.md:84-92`
in the SDK), on a FAST measured at 476-529 ms. How the 85 ms splits between the sensor read, the LUT load and a
shorter stale waveform is unknown; step 1 splits it.
