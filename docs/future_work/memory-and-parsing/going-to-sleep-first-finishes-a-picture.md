# Going to sleep first finishes a picture

Part of [Memory and parsing](../memory-and-parsing.md). Planned for: 2.61.

**Open (R409).** When Power puts the reader to sleep, the screen that is open does one more round of its work first. In
a book the reader may then begin to prepare the pictures of a page ahead, and nothing can interrupt that any more. On
the Murphy M3 this was 2.9 of 5.3 s, in a test book with 600 small PNGs (2026-12-29).

**Why it matters.** Mostly the wait: the reader seems not to have taken the key. There is a small loss too, by reading
the code: with Auto Turn on, a turn that falls due in that moment is still made and saved, so the book opens one page
further on. At 30 s a page that would be about one sleep in thirty.

**Where.** `ActivityManager::goToSleep()` (`src/activities/ActivityManager.cpp:767`) calls `loop()` so that the sleep
screen is drawn at once, and `loop()` runs the open screen's own `loop()` before it changes screens. The turn is in
`EpubReaderActivity.cpp:1203-1206`. `ActivityManager::closeForRestart()` leaves `loop()` out for this reason.

**Next step.** Do not run the open screen's `loop()` while `sleepTransition` is set. Then try sleep from a book, from
the reader's menu and from Home, with Auto Turn on and off: something may rely on the extra round.
