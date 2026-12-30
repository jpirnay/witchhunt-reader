# A swipe from the left edge does not leave USB Drive

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: 2.61.

**Open.** On touch boards a swipe to the right from the left edge is Back, as the
[user guide](../../user-guide/controls-and-touch.md) says. On the USB Drive screen it does nothing. Found by reading the
code (2026-12-28), after a tap on the "« Back" hint was seen to do nothing there on a Murphy M3 (#1458).

**Why it matters.** Little: a tap on "« Back", the Exit button, the Back key and a press set to Back all leave the screen
since 2.60. The swipe is the one way back that works on every other screen and not here.

**Where.** `ActivityManager::loop()` (`src/activities/ActivityManager.cpp`): while `requiresExclusiveStorageLoop()` is
true it takes a short branch, which calls `dispatchHintStripTap()` but not `dispatchEdgeSwipeBack()`.

**Watch out.** While a computer uses the card, nothing may read it. `dispatchEdgeSwipeBack()` only injects the Back key,
and the screen ignores that key as long as a computer is connected. Check that the swipe the screen handles itself
(up from the bottom edge) is not taken twice.

**Next step.** Call it in the short branch before the screen's own pass, and try it on a touch board without a cable and
with a computer connected.
