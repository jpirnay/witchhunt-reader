# Vendor datasheets

Local copies of the datasheets for the display controllers on the boards this firmware builds for.
Where a board has no on-glass controller (LilyGo T5S3), the folder keeps its panel and panel-power IC
sheets instead. Which unit carries which controller, and which driver runs it, is in
[eink-controllers.md](../contributing/eink-controllers.md).

Each file is kept byte for byte as downloaded. When you add or replace one, add its row here with the
source URL, the date it was fetched and its SHA-256, so the next reader can tell which revision a
citation refers to.

## Files

| File | Part | Revision | Used by | Source | Fetched |
|---|---|---|---|---|---|
| `ssd1677.pdf` | Solomon Systech SSD1677 | Rev 1.0, Nov 2018, 47 pp. | X4, X4 Pro and X4 Classic (SSD1677 units), Picco (all panels but the SE0400NQW47), Sticky | Committed without a source in c699a618. Byte-identical to [osptek/display-epd-4.26inch-480x800 @ 4dda8930, `SSD_1677_447731c055.pdf`](https://github.com/osptek/display-epd-4.26inch-480x800/blob/4dda8930794924713c0def9d492cc7b91464139f/versions/EPD0426A02/datasheets/SSD_1677_447731c055.pdf) (compared 2026-12-03) | 2026-11-20 |
| `UC8179.pdf` | UltraChip UC8179c | IC version c_C, datasheet rev 0.6 "for TFT module use only", 26 Nov 2019 | X4, X4 Pro and X4 Classic (UC8179 units); original X3 units (see below) | Committed without a source in 8f8481e5. Same revision as the [CursedHardware mirror](https://cursedhardware.github.io/epd-driver-ic/UC8179c.pdf), but not the same bytes | 2026-11-20 |
| `UC8253.pdf` | UltraChip UC8253c | IC version c_A, datasheet rev 0.61, 25 Nov 2020 | Murphy M3. **Not the X3**: see below | [files.waveshare.com/upload/7/7a/UC8253c.pdf](https://files.waveshare.com/upload/7/7a/UC8253c.pdf) | 2026-12-03 |
| `SSD2677.pdf` | Solomon Systech SSD2677 | Rev 1.0 "Advance Information", 28 Mar 2024, 35 pp. | Picco (SE0400NQW47 panel), Sticky (newer units) | [files.waveshare.com/wiki/common/SSD2677_1.0.pdf](https://files.waveshare.com/wiki/common/SSD2677_1.0.pdf) | 2026-12-03 |
| `ED047TC1.pdf` | E Ink ED047TC1 panel | Version 1.0, 19 Mar 2015 | LilyGo T5S3 (closest available sheet: see below) | [Xinyuan-LilyGO/T5S3-4.7-e-paper-PRO @ 87436b5c, `hardware/ED047TC1.pdf`](https://github.com/Xinyuan-LilyGO/T5S3-4.7-e-paper-PRO/blob/87436b5c9d0d4fc09f44ef43a4fb5d41a757494a/hardware/ED047TC1.pdf) | 2026-12-03 |
| `TPS65185.pdf` | Texas Instruments TPS65185, PMIC for E Ink panels | SLVSAQ8G, Feb 2011, revised Sep 2017 | LilyGo T5S3 (panel rails and VCOM) | [ti.com/lit/ds/symlink/tps65185.pdf](https://www.ti.com/lit/ds/symlink/tps65185.pdf) | 2026-12-03 |

SHA-256:

```
4b5cc241f410722e54c4d756424907b90ed988502216ed5ed864dd0df78b7e0c  ssd1677.pdf
d7adc4bffdf266983c9f19ab625487e6173465e098a59d442bba9fc562627301  UC8179.pdf
cab2abf7890f2274fef0d26727c03c5c3fcb2b38d0c24a4b3c3f8ca377f5457f  UC8253.pdf
a2245bbaef593b14fc1ca9c42ea6dfcfb1ef6799a966246b5f23388b0f49ce2a  SSD2677.pdf
c8c3d8be57e8ff3d798739f38458b07a386286293d465f95ede462c1069b5c37  ED047TC1.pdf
e2b79f7fc9c3d19c88387bffa7de95811b244f449e7666be877b08f92210c718  TPS65185.pdf
```

Notes on single files:

- **UC8253.pdf** replaced rev 0.6 (13 Oct 2020, committed in c699a618 without a source, SHA-256
  `bee25538…c91c125`). Rev 0.61 changes the FB pin description, the booster application circuit, the DC
  characteristics and the serial-interface timing (its revision history, p. 76). The command pages are
  unchanged: p. 22, which `Uc8253MurphyLuts.h` cites for the LUT layout, matches the old copy.
- **SSD2677.pdf**: an older "Product Information" sheet, Rev 1.1 of Aug 2023 (19 pp., on buydisplay.com
  and laskakit.cz), is a preliminary brief with a shorter command description. The Advance Information
  sheet supersedes it, so the folder keeps only that one. Both describe the part as a colour (Spectra
  3100) driver. On the Picco and Sticky it drives black-and-white glass.
- **ED047TC1.pdf**: our docs and the T5S3 waveform name the panel ED047TC2
  ([lilygo-t5s3-display-stack.md](../lilygo-t5s3-display-stack.md)). LilyGo's repository for the board
  ships only the ED047TC1 sheet, and no ED047TC2 sheet was found in public. The two share size and
  resolution. Use the TC1 sheet for the mechanics and the electrical interface, not for the waveform.

## Coverage by board

| Board | Controllers | Local sheet |
|---|---|---|
| Xteink X4 | SSD1677, UC8179 or UC8279 | `ssd1677.pdf`, `UC8179.pdf`; UC8279 none |
| Xteink X3 | original units: UC8179c (chip revision read, see below), called UC8253 in code; newer units: UC8279d | `UC8179.pdf` for original units; UC8279d none |
| Xteink X4 Pro | SSD1677, UC8179 or UC8279 | as X4 |
| LilyGo T5S3 | none on glass: ED047TC2 panel, TPS65185 PMIC | `ED047TC1.pdf` (sibling panel), `TPS65185.pdf` |
| Murphy M3 | UC8253 | `UC8253.pdf` |
| Onyx BOOX Picco | SSD2677 (SE0400NQW47 panel), SSD1677 (others) | `SSD2677.pdf`, `ssd1677.pdf` |
| Xteink X4 Classic | SSD1677, UC8179 or UC8279 | as X4 |
| Seeed reTerminal Sticky (experimental) | SSD1677, SSD2677 on newer units | `ssd1677.pdf`, `SSD2677.pdf` |
| EEGO Reader A4 | UC8279C | none |

## Xteink X3: use the UC8179c sheet

The firmware calls the original X3 controller UC8253 (`Uc8253X3Driver`,
`BoardConfig::DisplayController::UC8253`). The name dates from the FreeInk SDK's first commit
(e2ed8f72, 2026-06-02), which listed the X3 beside the Murphy M3. The community-sdk, where X3 support
began, never named the chip. The evidence rules out the UC8253c and fits a UC8179c whose OTP is blank:

1. **Output channels.** The UC8253c has 240 source and 480 gate outputs (`UC8253.pdf` p. 3, p. 7). One
   chip drives the X3's 792 columns. The UC8179c has 800 and 600 (`UC8179.pdf` p. 3, p. 7), and the driver
   addresses 792 × 600.
2. **Command layout.** Every format the driver depends on is the UC8179c's:

   | Command | UC8253c (`UC8253.pdf`) | `Uc8253X3Driver` sends | UC8179c (`UC8179.pdf`) |
   |---|---|---|---|
   | PSR `0x00` | 2 bytes (p. 14) | 2 bytes, `3F 0A` | 1 byte (p. 12) |
   | PWR `0x01` | 5 bytes (p. 16) | 5 bytes, `07 17 3F 3F 17` | 5 bytes (p. 13) |
   | BTST `0x06` | 3 bytes (p. 19) | 4 bytes, `25 25 3C 37` | 4 bytes (p. 16) |
   | LUTs `0x20`–`0x24` | 7-byte groups: a group repeat, then two states of two phases (p. 22) | 6-byte groups: one level byte for four phases, four frame counts, a repeat | 6-byte groups (p. 19) |
   | TRES `0x61` | 3 bytes, at most 240 × 480 (p. 32) | 4 bytes, `03 18 02 58` = 792 × 600 | 4 bytes, up to 800 × 600 (p. 31) |
   | PTL `0x90` | 7 bytes, 8-bit horizontal banks (p. 37) | 9 bytes | 9 bytes, 10-bit horizontal banks (p. 36) |

3. **Measured on the X3.** The gray lab found the LUT plane mapping of the UC8179c's DDX table on our X3
   (`tools/camera-lab/README.md`, "The Xteink X3", 2026-11-07). PLL `0x09` is 80 Hz in the
   UC8179c table (p. 24), and the X3's FAST time fits 80 Hz frames: 383 ms predicted, 382 ms measured
   (2026-12-01). The FAST bank of 2026-12-13 runs two frames more: 408 ms.
4. **Revision read.** On `0x70` the UC8253c returns a reserved byte and then its chip revision, fixed at
   `0x09` (`UC8253.pdf` p. 33). The UC8179c returns three bytes of product revision and three of LUT
   revision, all from OTP and `FF` when unprogrammed, then its chip revision `0x0C` (`UC8179.pdf` p. 32).
   Original X3 units read `FF FF FF FF FF`, with a status read (`0x71`) of `0x13`
   ([calendula-os#350](https://github.com/chongfun/calendula-os/issues/350)). A status byte that is not
   all ones or all zeros shows the chip drives the line, so the missing `0x09` is real. An X4 Pro UC8179
   unit reads `00 00 01 FF FF` (FreeInk `XteinkDetect.cpp`), the same layout with a product ID programmed.

The UC8179c defines neither the second PSR byte (`0x0A`) nor `0xE1 0x02`, but the X4 Pro's UC8179 driver
sends the same `3F 0A` and `E1 02` (`Uc8179Driver.cpp:112-125` in the SDK), and its chip is a confirmed
UC8179. The sheet says what happens to them (p. 40): "When too many parameters are input, the chip accepts
only defined parameters, and ignores undefined ones." The sheet gives no analog values or waveforms for the
X3's glass: the X3's OTP is blank, so the driver loads every LUT from registers.

**Confirmed on the X3.** The boot probe reads seven bytes of `0x70` since SDK `8ad9e60f`. On an original X3
(MAC 70:af:09:5f:8a:84, 2026-12-03) Boot Diagnostics showed `ver FF FF FF FF FF FF 0C`: six blank OTP bytes,
then CHIP_REV `0x0C`, the UC8179c's value (`UC8179.pdf` p. 32). A UC8253c would have returned `0x09` in its
second byte. That is one unit; the marking on the driver IC of an opened unit would settle it for good. No
teardown photo of that IC had been published by 2026-12-03.

A [firmware analysis of the X3](https://gist.github.com/CrazyCoder/82fec0bbd0e515dcc237d3db7451ec6f)
names the part SSD1677. That is wrong: `0x00` PSR, `0x61` TRES and the `0x10`/`0x13` data commands are
UltraChip's command set, not the SSD1677's. (Solomon's SSD2677 uses some of them, but it does not match the X3
either: its PWR takes six bytes, `0x90` is its OTP program mode and it has no `0x13`.)

## Not available

Searched on 2026-12-03 across UltraChip's site, distributor mirrors (Waveshare, BuyDisplay, Orient
Display, LaskaKit), [CursedHardware/epd-driver-ic](https://github.com/CursedHardware/epd-driver-ic),
GitHub code and issues, ESPHome's UC8279 driver (esphome/esphome#20545) and Chinese-language sources:

- **UC8279, UC8279d, UC8279C** (X4, X4 Pro and X4 Classic UC8279 units, newer X3 units, EEGO A4): no
  public datasheet. Every open driver for them, the SDK's included, comes from stock firmware and
  measurement. The SDK's `docs/display-driver-references.md` lists a "UC8279d datasheet" as a source for
  the X3 driver, but neither repository holds a copy. Ask UltraChip, or Xteink or EEGO, for one.
- **ED047TC2** (T5S3 panel): no public sheet. See `ED047TC1.pdf` above.
- **The X3's original controller**: a UC8179c by its chip revision (above), so `UC8179.pdf` is its sheet.

Two mirrors refuse scripted downloads (HTTP 403): buydisplay.com/download/ic/ and orientdisplay.com.
They may still hold the source files of the two copies committed without a URL.
