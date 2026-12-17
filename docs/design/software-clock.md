# The X4's software clock — design

> **Status.** Implemented: `lib/hal/ClockKeep.h` (the arithmetic, host-tested in `test/clock_keep`) and
> `lib/hal/HalClock.cpp`. The measurements are from one X4 against a PC on NTP, on USB power at room temperature
> unless they say otherwise. The last section lists what is not measured.

The X4 is the only supported board without a clock chip. Awake, its wall clock runs on the crystal and needs no help.
Asleep only the RTC domain's tick counter runs, on an RC oscillator, and only while the chip has power: with **Use
Clock** on, or on USB.

## What was wrong

Fifteen deep sleeps of 10 and 30 minutes left the clock 3,843 ppm fast on average (+1,835 to +5,832): 5.5 minutes
per day asleep.

- The IDF converts a whole deep sleep with a calibration over 10 cycles of the counter's clock, taken just before the
  sleep, in the warm chip (`sleep_modes.c`, `RTC_CLK_SRC_CAL_CYCLES`). RC_SLOW runs faster in the cooling chip: the
  IDF's count was 2,870 ppm long.
- Our drift model added to that. It assumed that the oscillator runs fast when warm, the opposite of what it does here.
- The model also nudged the clock every 10 minutes while the crystal kept it, and rescaled restarts.
- Its NTP learner blended the error it found as if it were the model's scale, so a clock that was right pulled the
  scale down.
- A boot that had lost the time stored no usable anchor, so each restart before the next sync or sleep set the clock
  back to the epoch in NVS.

## The clock now

An anchor in RTC memory: the wall clock and the raw counter (`rtc_time_get()`) read together. After a reset or a sleep
the clock is the anchor plus the ticks since. Awake it is only moved along: every 10 minutes, and at `esp_restart()`.

How ticks become time decides the error. Each row is the error over a sleep, in ppm (1 ppm is 0.0864 s a day):

| Estimate | Sleeps | Mean | Scatter (sd) |
|---|---|---|---|
| RC_SLOW ticks x the calibration of the boot after the sleep (576 cycles) | 15 | +186 | 469 |
| RC_SLOW ticks x a later, longer reading (4096 cycles) | 15 | +411 | 446 |
| RC_FAST/256 ticks x one 1024-cycle reading at the wake | 10 | +1,468 | 130 |

A constant offset can be taken out, scatter cannot. So the X4 sleeps on RC_FAST/256, reads that oscillator once
at the wake (14 ms) and multiplies by a fixed rate, the mean of those ten sleeps. Each NTP sync trims it by a quarter of
what the sleeps since the last one were off (`learnFastRate()`).

What the finished code did, as the clock's error over the sleep:

| Run | Sleeps | Error |
|---|---|---|
| One night, 30 minutes each | 20 | mean +37 ppm, sd 157, worst +396; 1.3 s fast in all after 10 h |
| An evening, 10 to 30 minutes each, two of them while the chip cooled down from charging and flashing | 6 | mean -90 ppm, sd 340, worst -551; 0.3 s slow in all after 74 minutes |
| One 8-hour sleep on battery (a test build with the same reading and rate) | 1 | 8.4 s fast, +292 ppm |

Over many sleeps the scatter averages out. A night slept in one piece has a single reading at its end: cut from the
20-sleep night, such stretches come out about 200 ppm off, 5 to 6 s for 8 hours. Waking every 30 minutes for a
reading would bring that to 1 or 2 s. It is left out: the clock shows minutes, and every Wi-Fi connection sets it.

- **The switch** is the last step before `esp_deep_sleep_start()` (`HalClock::sealForDeepSleep()`). The bootloader
  keeps the source it finds and the app's startup puts RC_SLOW back, whichever app that is, so awake, light sleep, the
  other slot's firmware and the X3 are untouched. `CONFIG_RTC_CLK_SRC_INT_8MD256` would change all of them.
- **Two kinds of tick.** From the app's startup until the counter is read, it counts RC_SLOW again. Those ticks are
  split off by esp_timer plus a fixed 8 ms for the time before esp_timer's zero (`kBootSlowGapUs`).
- **The reading's place in the boot matters.** The oscillator slows in the chip as it warms: over the 20-sleep night it
  read +1,505 ppm at 21 ms and +1,976 at 1 s. `HalClock::noteWake()` therefore runs at a fixed point, first in `setup()`,
  at 21 ms. Reading later, or several times over the first second, did not scatter clearly less (132 to 227 ppm).
- **Not corrected:** light sleep, where the IDF's count came out 126 ppm long in two runs of 5 minutes: 0.9 s for two
  hours of reading.
- **Cost:** 14 ms a wake, and 5 uA in deep sleep by Espressif's figure. Use Clock itself holds the chip's supply up,
  which costs far more.

## When the time is lost

The counter and the anchor go with the power: Use Clock off on battery, an empty battery, the reset button. The clock
then starts at the epoch stored in NVS at the last sleep or sync. That is a lower bound, good for certificate
dates and file dates, and no time of day: `HalClock::isTimeOfDayKnown()` is false, and the clock shows "--:--", until
NTP or a client sets it.

A new firmware image may keep the snapshot at another address, as the linker places it, and an older one has another
layout. The boot then takes the IDF's own clock, which the IDF carries over a restart by the counter's ticks since the
last boot. That is rougher: flashing one test image over another after two hours awake cost 29.5 s.

## Not measured

- Whether the 292 ppm of the battery night belong to battery power or are one reading's scatter.
- The oscillator's temperature dependence asleep. Awake it moved by about 500 ppm per degree of the chip's sensor; the
  reading at the wake follows a steady temperature, not one that changed during the sleep.
- Another X4. The learner is there for it.
