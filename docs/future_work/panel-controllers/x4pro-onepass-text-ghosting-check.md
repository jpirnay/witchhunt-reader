# X4 Pro: CrossPoint #4608's one-pass ghosting, checked on ours

Part of [Panel controllers](../panel-controllers.md).

**Source:** [upstream-commits review](../../superpowers/specs/2026-12-03-display-datasheet-review-upstream-commits.md),
"CrossPoint #4608". Board: the X4 Pro, UC8179 units (report A) and UC8279 units (report B).

**Open.** Users of CrossPoint 2.1.0rc reported:

- **Report A** (rc1/rc2, "uc8179"): heavy debris with AA on, worst on the home screen after leaving a book. It
  persists across page turns, is gone with AA off, and is back when AA is turned on again. Two maintainers with UC8179
  units could not reproduce it.
- **Report B** (rc03, UC8279, AA on): the background darkens with every page turn until it is fully gray.

The review's likely cause of A (an inference, no device run) is upstream's charge-map one-pass path, which CrossPoint
#4362 turned on: a pixel that stays white gets only the hold code until its charge passes `_median + 11`, so a pixel
that a UI screen left not quite white is not fully re-driven. Our lab found that pass's gray depends on where it
starts: 31 % from white, 0 % from black ([grayscale-aa-rendering.md](../../grayscale-aa-rendering.md)). B cannot be
decided without the reporter's VER ID. Candidates: rc03's UC8279 text bank (fixed by 5cc4da3c after rc03), or hold
drift in the charge map.

**Are we exposed?**

- **UC8179 X4 Pro:** different code. Our one-pass text uses `RestTextAa` (`Uc8179Driver.h:14-15` in witchhunt),
  switched per page by `OnePassTextScope` (`src/activities/reader/EpubReaderActivity.cpp:6727`) through
  `displayGrayFrameStart`. After a B/W frame that was not clean, it drives every pixel of the next page
  ([grayscale-aa-rendering.md](../../grayscale-aa-rendering.md), "X4 Pro with UC8179: a pixel at its target rests").
  Measured on one unit over 150
  pages; report A's sequence (book → home → book) was never run here.
- **UC8279 and SSD1677 X4 Pro / X4 Classic:** upstream's charge-map code is in witchhunt but not reached. It starts
  only from `beginGrayscale(Overlay)`, and our firmware never calls the Overlay base: its only `displayGrayscaleBase`
  call passes `GrayscaleMode::Absolute` (`lib/hal/HalDisplay.cpp:719`). The UC8279 has no one-pass hook in witchhunt,
  so it runs two-pass AA.
- **C3 X4:** no PSRAM, so the path does not exist there.

**Do not port** CrossPoint's call that turns the path on (`renderer.displayGrayscaleBase(mode)` in
`ReaderRefreshScope`, `src/activities/reader/ReaderUtils.h:214` at CrossPoint d22703897). It would start upstream's
charge-map pass on every X4 Pro AA page, on all three controllers.

**Device test** (UC8179 X4 Pro): report A's sequence with AA and one-pass text on. Open a book, turn pages, go to
Home, open the book again; 30 pages in all. Look for debris on Home and on the pages after it.

**Gate.** Debris on our build is a bug in our `RestTextAa` path, to be filed and fixed. A clean run closes this item.

**Expected gain.** None in speed: it rules a reported artefact in or out for our build.
