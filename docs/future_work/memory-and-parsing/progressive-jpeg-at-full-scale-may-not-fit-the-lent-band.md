# A progressive JPEG at full scale may not fit the lent band (C3 boards)

Part of [Memory and parsing](../memory-and-parsing.md).

**Accepted, not measured.** The progressive decoder's band holds `maxV` block rows of coefficients for the whole width.
The image decoder review of 2026-11-30 estimated this from the code (H3) for a 4:2:0 picture about 900-1,055 px wide
decoded at 1/1: the band needs 50-56 KB, against about 52 KB in the lent secondary buffer. Such a decode would step down
to 1/2, scaled up and stamped coarse. `ImageBlock::CoarseRedecodeScope` decodes it again once memory allows.

**Why it is accepted.**

- A decode runs at 1/1 only when the picture is shown at more than half its own width. On the X3 and X4 in portrait,
  that means pictures narrower than about 1,000 px drawn at full column width, or landscape reading.
- Progressive JPEGs are rare: 23 of 775 JPEGs in the census of 2026-12-02 (179 EPUBs on the maintainer's machine).
- The outcome is a softer picture for a while, not a lost one.
- The S3 boards keep their secondary buffer and have PSRAM, so they do not hit this.

**Where.** `lib/ProgressiveJpeg/ProgressiveJpeg.cpp`, `geometryFor`: `g.bandBlockRows = maxV` for a frame with more
than one component.

**Next step, if a device log shows the step-down on a picture that matters.** Hold only the DC of the MCU row instead
of every block row. The reviewer estimated about 34 KB at 1,055 px. That changes the parked-decode layout, so the
checkpoint magic must be bumped.
