# Pale areas are white in gray pictures

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: 2.61 (decided 2026-12-29).

**Open (R406).** With **Images** on "Display", a pale area of a picture comes out white on the X3. In a small drawing of
a lighthouse the two beams of light (gray 225 of 255) are not there. Unlike most pages here, this one was seen on a
reader and its cause was tried on the glass (2026-12-29, the build of #1466). For "Black & White" #1466 cured the same
symptom, which has another cause there.

**Since when.** Since `1ccd74212` (2026-05-26), which made the base under the grays a dither. Every release since then
has it, 2.55 to 2.58 too.

**Why it matters.** Pale parts of a drawing or a map disappear. In photos about half of the pixels meant to be gray stay
white as well; there the dither around them keeps the tone.

**Where.** The page is drawn in black and white first, then a gray pass goes over it.
- That pass can only lighten: light gray (`lut_x3_bw_gc`) is three frames toward white, dark gray (`lut_x3_ww_gc`)
  two, the other two tables rest (`Uc8253X3Luts.h:147-163` in the SDK). So gray comes only out of a pixel the base drew
  black.
- The base is an Atkinson dither (`dither1Bit()`, `DitherUtils.h`, `OneBitRule::UnderGrays`), which puts no dot into an
  area of 224 or lighter. In the beams about a third of the pixels are marked light gray, every one of them on white.

**Which readers.** Seen on the X3 only. By reading the code also the X4, X4 Pro, X4 Classic, Picco and Sticky, whose
gray pass goes over the same base. Not the LilyGo T5S3 and the EEGO A4, where a gray pixel does not depend on the base.
The Murphy M3 was not looked into. In Dark Mode (but on the Picco, whose gray pass runs there too) and without text
anti-aliasing only the base is shown, so there pale areas are white on every reader.

**Tried on the X3**, looked at by the owner:

1. *Four fields.* Light and dark gray over black are gray, both over white are as white as paper. On one phone photo,
   rough, light gray stands at about 80 % of the way from black to white and dark gray at about 50 %.
2. *Black under every gray.* The lighthouse "looked fine", the photo "turned out too dark (unacceptable)", a line
   drawing "a bit too dark" but "still acceptable". Out.
3. *The dots of Black & White as the base* (`OneBitRule::BlackAndWhite`). No beams to be seen; photo and drawing were
   "looking fine". All 442 dots it adds stand on light gray pixels, and the gray pass lifts them: the beams come out
   about 1 % darker than the paper, by calculation, against 5 % in Black & White.

**Next step.** Two separate things:

- The third try is worth having without the beams under Display. By the code it shows pale areas in Dark Mode and
  without anti-aliasing, and base and Black & White become one file per picture: one rule and one cache less. Not tried
  in those two modes.
- For the beams under Display the base needs black under some more of the light gray pixels, in pale areas only and not
  in photos. The owner wants one rule for all readers and no setting for it. Look at a photo, a drawing and the
  lighthouse on the X3 and on the Picco before anything is merged.
