# Picco and Sticky: init values the SSD2677 sheet reserves, and reset timing

Part of [Panel controllers](../panel-controllers.md).

**Findings:** S2677-03 and S2677-05 ([Solomon review](../../superpowers/specs/2026-12-03-display-datasheet-review-solomon.md)).
Boards: the Picco SE0400 and the Sticky, both SSD2677. All stock parity; none has shown a fault.

Lines are in `Ssd2677Driver.cpp` at SDK `aa0074c6` unless stated. The drivers are in
`libs/display/FreeInkDisplay/src/driver/`, the bus in `libs/display/FreeInkDisplay/src/bus/`.

**S2677-03: two Picco init writes may be dead.** The Picco's PSR is `27 09` (`:29`), so LUT_EN = 0. The sheet: "0:
During reset, auto load LUT from OTP if it is valid. When PON/DRF, analog setting will follow the content of OTP ...
1: ... analog setting will follow the content of MCU" (P 16/35). Read literally, the chip ignores the Picco's `0x01`
voltages (`:31`) and `0x82` VCOM (`:39`, whose OTP_VCM bit is also 0, P 24/35) in favour of the OTP. Do not tune
those values expecting an effect until this is checked.

Test: change VSPL in `0x01` by a few volts on a bench Picco and look for any change in a gray pass.

**S2677-03: reserved values and commands.** The sheet: "The bit which has been written as "0" or "1" in Table 7-1
must be followed. Otherwise, device malfunction may occur", and commands or parameters not shown are reserved
(P 14/35). As stock does, the driver sends:

- BTST byte D = `0xC1` on both boards (`:32`, `:49`): VGHSSC_DRV = 100b, listed as reserved (P 19/35); the POR value
  is `0xA3`.
- `0xE0 = 0x10` and `0x12` (`:37`, `:53`, `:178-179`): bit 4, which the sheet shows as 0 (P 25/35).
- Picco PTLW (`:30`): VRED = `0x2A8`, 680; the POR is `2A7h`, 679 (P 24/35).
- Sticky TRES (`:52`): VRES = 680 with G_start 0, where the sheet asks for G_start + VRES < 680 (P 22/35).
- Commands the sheet does not list: `0x20` with a 535-byte LUT (`:83`, `:383`, `:389`), `0x62`, `0xE7` and `0xE9`
  (`:33-41`, `:49-57`), and `0xA5` (`:182`).

No test is needed for parity.

**S2677-05: reset timing and SPI timing** (the figure and the table were read by column order).

- Reset. The Picco uses `bus.reset()` (`:152`; `bus/EpdBus.cpp:222-227`): 10 ms low, 10 ms high, then a BUSY wait.
  The Sticky uses 20 ms low and 10 ms high (`:146-150`). The panel probe uses 10 ms low and a 40 ms settle for the
  Picco and calls those stock values (`Ssd1677Driver.cpp:183-184`, `:319`). The sheet's RST_N trace carries "20ms
  (min.)" and draws BUSY_N "INVALID" until the OTP load ends (P 27-28/35). If the 20 ms is the low pulse, the Picco's
  10 ms is too short. Either way the first BUSY wait falls in the window the sheet marks invalid, and the ActiveLow
  wait's 100 ms look-for-assertion loop is what covers it (`bus/EpdBus.cpp:369-378`). The Sticky lost that loop for
  its command waits in b53dc345; that check is with the Sticky's other items in this folder.
- SPI. Both boards run 20 MHz (`libs/hardware/BoardConfig/include/BoardConfig.h:2105`, `:2495`), the sheet's "Maximum
  SPI write speed 20MHz" (P 5/35). Its setup and hold of 30 ns each (P 31/35) do not fit a symmetric 50 ns clock and
  are met on paper only up to 16.7 MHz. Stock runs 20 MHz too. The bit-banged reads at about 100 kHz are far inside
  the 2.5 MHz read limit.

Test (S2677-05): none unless stray pixels or failed inits show up. For the reset, compare the Picco's init success
over 100 wakes at 10/10 ms and at 20/40 ms, but only if a failed wake is ever seen.

**Gate.** S2677-03: a visible change in the gray pass makes the writes live; none means record them as dead, and keep
them for parity. The reserved values change only if a fault is traced to one. S2677-05: a failed wake, or stray
pixels.

**Expected gain.** None known. This is risk and parity.
