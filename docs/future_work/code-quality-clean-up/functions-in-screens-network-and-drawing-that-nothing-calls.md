# Functions in screens, network and drawing that nothing calls

Part of [Code quality clean-up](../code-quality-clean-up.md). Planned for: after 2.60, not picked yet.

**Open.** Names searched in `src`, `lib` and `test`:
- Drawing and HAL: about thirty functions, such as `cleanupGrayscaleWithFrameBuffer()` and `refreshDisplay()`; the X4's
  pins in `HalGPIO.h` (`EPD_SCLK` and others), which look like the truth for all boards and are used by none; the
  "strip" that is always the whole frame (`isStripActive()`, `glyphIntersectsStrip()`, `getWriteOriginY()`);
  `storeBwBufferRect()`, which only ever stores the whole frame; the carousel's cache of frames, whose size is one; five
  icon headers.
- Reader: `skipNextButtonCheck`, `triggerWithRefreshCycle()`, the debug overlay of the background build, and a test in
  the end-of-book branch of `loop()` that can never be true.
- XTC and lists: `loadPageStreaming()`, `isValidXtcFile()`, `onNextRelease()` and its neighbours.
- Network: `clearCredentials()`, `getOtaSize()`, `isUpdateInProgress()`, the state `CONNECTED` of the Wi-Fi screen,
  which is never entered.
- Statistics: the live card of the Reading Stats screen, which cannot run because the reader has ended by then.
- Scripts: two old notebooks, and eight generators of test books that nothing names.

**Why it matters.** They make the interfaces look larger than they are. The pins mislead.

**Where.** `lib/GfxRenderer`, `lib/hal`, `lib/Xtc`, `lib/EpdFont`, `src/network`, `src/activities`, `scripts/`.

**Size and risk.** About 1,840 lines in several PRs, nearly 500 of them in `scripts/`. Low risk, but the character
drawing is hot code: compare the assembly there.

**Next step.** One PR for each line above. Move the generators whose book is still used beside that book. Check each
name again before it goes: a call through a macro is not found by a search.
