# X3: residue after every FAST refresh (handover, 2026-12-09)

**Open. Cause not found.** For whoever continues on another machine. That machine has the repo and may have the X3. It
does not have the first machine's session notes, logs, the camera lab or the issue photos (they are on
[#1064](https://github.com/jpirnay/witchhunt-reader/issues/1064)). Line numbers are on master `ec31939c4` (SDK pin
`e04f5f6b`).

Earlier thread on the same panel: branch `origin/docs/x3-ghosting-handover`, `docs/future_work/x3-ghosting.md` there
(report of 2026-11-29, its candidates, a capture walk, and how to flash app1 safely). Read it too.

## The report

- The owner: "every single fast refresh shows noticeable residue". The previous screen stays visible after a B/W FAST.
- The owner: "older versions did not leave that much residue behind for fast pure bw refreshes". **2.50 was fine**
  (released 2026-11-10). The owner suspects something after one-pass anti-aliasing.
- The owner: residue is clearer on **large black areas** than on text.
- Issue #1064's photos (reporter, X3, a build near 2.56) show it plainly: on System Information page 2, page 1's text
  ("792 x 528 px", "ESP32-C3 rev 4", the Memory and Flash rows) is readable in light gray. One photo was taken 15 s
  after boot.
- The 2026-11-29 report (the other branch) was already on 2.55 code (a dev build of `9f95aeabb`). So whatever changed,
  part of it came between 2.50 and 2.55, before the 2.56 refresh-policy work.

## Established by reading (do not re-derive)

**The waveform and the panel setup have not changed since 2026-06-02.**

- The `_fast` bytes are the same since SDK `3a6e6bb0`
  (`freeink-sdk/libs/display/FreeInkDisplay/src/lut/Uc8253X3Luts.h:64`). They are community-sdk's "papyrix turbo"
  bank, not a stock Xteink waveform.
- `initController()` is byte-identical since then: PSR `3F 0A`, PWR `07 17 3F 3F 17`, VCOM DC `24`, BTST
  `25 25 3C 37`, PLL `09` (80 Hz, about 12.8 ms a frame), `E1 02`.
- A FAST loads all five LUTs with CDI `0x29 0x07` every time (`Uc8253X3Driver.cpp:266`). Nothing carries over.
- No temperature compensation: the driver never reads the sensor (TSC), so cold slows every drive.

**What the banks give each pixel.** The X3's LUT layout is UC8179c's (`docs/vendor/UC8179.pdf`): groups of 6 bytes,
a level byte for four phases, four frame counts, a repeat. H = toward black, L = toward white, numbers in frames.

| Bank | White stays (WW) | Black to white (BW) | White to black (WB) | Black stays (BB) |
|---|---|---|---|---|
| `_fast` (every B/W FAST) | L2 | L18 | H18 | H2 |
| `_half` (the X3's HALF since 2.56) | L24 | L24 | H24 | H24 |
| `_full` (full sync, from a white DTM1, so only WW and WB fire) | H24, then L24 | - | H24 | - |
| one-pass (`Uc8253X3Driver.cpp:43-48`) | rest | L18 | gray: L9 H12 L3 | H18 on every page |

The full sync is `_full`, a 200 ms pause, a `_normal` pass, a DTM1 upload and a `_fast` settle (about 2.2 s,
`Uc8253X3Driver.cpp:320-400`). It is the only clean that flashes every white pixel through black.

**Changes on the X3's B/W path after 2.50** (the X3 driver `.cpp` is identical from 2.50 to 2.53):

| First release | Change |
|---|---|
| 2.54 | SDK `12c7230c`: no DTM1 re-upload after a FAST, HALF or one-pass refresh; the controller's N2OCP copy is used. SDK `a5ddee47`: the rails go down after 120 s idle, and the next refresh stays FAST |
| 2.55 | SDK `c514b028`, firmware `fcf165457`: early power-on at a certain page turn, power-off not waited for (reader, or the fading fix) |
| between 2.50 and 2.55 (firmware) | the glyph blitter rewrite (`571abd776`, `949626302`, `ff33903ee`, `67bf2ec24`), the Lyra Tiles Home, `93f422a99` (clock ticks no longer count toward Settings' clean), the sleep-picture changes. See the other branch's doc |
| 2.56 | #1005 (`4e01d742e`): the X3's HALF is the plain `_half`, not the full sync. #1010 and #1035: HALFs are paid at activity and tab changes, and when a picture leaves. `11b4b50fb`: one setting for text AA, and **Fast (one-pass) is the X3's default**. Up to 2.55 the default was two-pass (`onePassTextAa=0`); a stored `textAntiAliasing=1` now loads as Fast |

- One-pass itself (SDK `1fa6fa42`, firmware `22de378f7`) is already in 2.50, opt-in. The owner had it on by 2026-11-29.
- The X3 has no 16-level gray path (`HalDisplay::grayLevelPlan()` returns nullptr there).
- Idle light sleep on the C3 dates from October, so it is in 2.50 as well.

## Device runs, 2026-12-09

X3 (MAC `70:AF:09:5F:8A:84`), app1 = master `0bf84e13c` (a `default` dev build). Room temperature, the owner's eye. Each
run is one trial. The device log confirmed every bank.

The screen was System Information, page 1 (full of text) and then page 2 (a blank lower half). The question was how
visible page 1's text is on page 2 after the observed FAST, page 1 to page 2.

| Run | Before the observed FAST | Ghost |
|---|---|---|
| 1 | page 1 by a full sync | none |
| 5 | page 1 by a full sync, then 20 s with no refresh | very faint |
| 2 | two FASTs since the full sync (page 2, page 1) | faint |
| 3 | page 1 by FAST, then a plain `_half` of page 1 (Refresh Screen) | faint |
| 4 | page 1 by a full sync, then 11 FASTs of the same frame (only `_fast`'s WW L2 and BB H2 fire) | faint |

What they show:

- **Only a full sync makes the next FAST clean.** A `_half` neither cleans the history nor makes it visibly worse. The
  hypothesis "`_half` whitens the background and the next FAST lands short of it" was tested in run 3 and failed at this
  resolution.
- `_fast`'s own 2-frame top-ups add residue (run 4 against run 5). On the Murphy the lab found a VSL touch on WW "made
  things much worse" (`tools/camera-lab/README.md:520-521`). The X3's `_fast` has one.
- **No short run reached "readable"** as in the issue photos. That needs a longer history.

What they do **not** show: whether 2.50 behaves differently on the same walk. Nothing older than master was run.

## Hypotheses, ranked

1. **A change between 2.50 and 2.55 changed what a FAST leaves.** The owner's "2.50 was fine" and the 2.55-era report
   point here. The candidates are in the table above.
   - The DTM1 skip changes no bits if N2OCP copies, and it does (a failed copy would misdrive whole pixels, and page
     flips looked right). Its timing differs only after the waveform.
   - The idle power-off affects only the first refresh after 120 s idle.
   - Not settled until a build A/B points at one of them.
2. **One-pass reading leaves the glass harder to clean** for the FASTs that follow (black re-driven H18 each page, no
   white top-up, gray recorded as black). The owner had it on before the 11-29 report; 2.56 made it everyone's default.
   Untested.
3. **The 2.56 cleanup regime makes it worse.** Before 2.56 the full sync ran at the reader's cadence HALF on
   pre-rendered pages, at reader exit, and at Settings entry after 4 FASTs. Now it runs only at boot, wake, sleep and a
   Dark Mode switch. The runs say only a full sync resets the panel, so residue now has nothing to clear it. This
   cannot explain the 11-29 report on its own.
4. **Temperature.** No compensation, and it is December. Compare builds on the same day, back to back.

## Next steps

1. **Build A/B: 2.50 against master on the same walk, by eye.**
   - The 2.50 release binary is on the GitHub release. For the serial log, build `default` from the tag in a worktree
     instead (`pio run -e default`; release builds keep only BTN, ACT basics and STATE).
   - Flash **app1 only**, using the otadata gate in the other branch's doc. Back up the card's `/.crosspoint/settings.json`
     first: an older build drops keys it does not know when it saves (`btnShortPower=Dictionary`, for example).
   - Walk: fresh boot, Home, Settings, System Information, then page 2 and page 1 alternately, looking at page 2 after 1,
     3 and 10 flips. Add a screen with large black areas, such as a Settings list with its selection bar, or a
     Home ↔ Settings round trip. On master, set `halfRefreshAfterImagePage=0` so Settings entry is a FAST on both. Repeat
     with a few reader pages before the walk, AA on as the owner reads.
   - **2.50 clean, master faint:** bisect with `default` builds of 2.53, 2.54 and 2.55. For 2.54, also try a test build
     that re-uploads DTM1 after every refresh (drop the `if (doFullSync)` guard at `Uc8253X3Driver.cpp:374`).
   - **Both equally faint on the same walk:** the FAST is unchanged, and the difference is in use. Go to step 2.
2. **One-pass against two-pass on master.** Read about 30 pages with `textAntiAliasing=1` (Fast), then the System
   Information walk. Repeat with `=2` (Two-Pass) and with `=0`. Do a full sync between arms (below).
3. **Only then panel code.** Directions to weigh with the owner, none decided:
   - a flash-based clean on the X3 at the checkpoints again (the full sync, or a cheaper flash);
   - `_fast` WW and BB top-ups set to rest;
   - one-pass rest rows.

   Measure any waveform change on the camera lab, which has an X3 mode (`tools/camera-lab/README.md`, "The Xteink X3";
   Tests 6-8 and `ui_ghost.py`). Judge a clean and the FASTs after it as a pair (`docs/grayscale-aa-rendering.md:470`).

## How the runs were driven

`tools/devctl.py` over the X3's port (on Windows: `MSYS_NO_PATHCONV=1 PYTHONUTF8=1`, `--port COM6`). `select:` matches
the whole label.

```text
# to page 1
cmd:ACT:SETTINGS:SYSTEM
cmd:BTN:DOWN
select:System Information
cmd:BTN:CONFIRM
idle:15000:SCREEN
# full sync of page 1: a polarity change makes the next frame a full sync. SET alone does not repaint, so flip pages.
cmd:SET:darkMode=1
cmd:BTN:RIGHT
idle:15000:SCREEN
cmd:SET:darkMode=0
cmd:BTN:LEFT
idle:15000:SCREEN
# the observed FAST
cmd:BTN:RIGHT
idle:15000:SCREEN
```

- **A plain `_half` of the current screen:** `cmd:BTN:POWER:DOUBLE`, with `btnDoublePower=7` (Refresh Screen, the
  owner's setting). Outside the reader it re-sends the frame as a HALF (`src/main.cpp:2619`).
- **A same-frame FAST:** `cmd:SET:btnDoublePower=8` (Fast Refresh Screen), then `cmd:BTN:POWER:DOUBLE`. Set it back to 7
  afterwards. `BTN:BACK:DOUBLE` also runs Back's own action and leaves the screen.
- The log names every refresh: `[RFSH] ... -> FAST|HALF` (the policy's choice), then
  `Wait complete: X3_DRF_fast|_half|_full|_onepass`. System Information page 2 sometimes refreshes twice: the uptime
  row.

## State at hand-over (2026-12-09, night)

- The X3 is on Home. app1 = master `0bf84e13c` (CI `default` build), otadata boots app1; app0 holds the owner's firmware
  and was not touched.
- Settings are as found: `darkMode=0`, `btnDoubleBack=0`, `btnDoublePower=7`, `refreshFrequencyPages=20`,
  `halfRefreshAfterImagePage=1`, `textAntiAliasing=1` (Fast), the Lyra Tiles Home. `btnShortPower=23` (Dictionary) is
  the owner's choice: keep it.
- Nothing was flashed and no code was changed in this session.
