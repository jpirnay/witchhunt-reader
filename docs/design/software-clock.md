# The X4's software clock — design

> **Status.** Implemented: `lib/hal/ClockKeep.h` (the arithmetic, host-tested in `test/clock_keep`) and
> `lib/hal/HalClock.cpp`. The measurements are from one X4 against a PC on NTP, on USB power at room temperature
> unless they say otherwise. The last section lists what is not measured.

The X4 is the only supported board without a clock chip. Awake, its wall clock runs on the crystal and needs no help.
Asleep only the RTC domain's tick counter runs, on an RC oscillator, and only while the chip has power: with **Use
Clock** on, or on USB.

## What was wrong

Fifteen deep sleeps of 10 and 30 minutes left the clock 3,843 ppm fast on average (+1,835 to +5,832): 5.5 minutes per
day asleep.

- The IDF converts a whole deep sleep with a calibration over 10 cycles of the counter's clock, taken just before the
  sleep, in the warm chip (`sleep_modes.c`, `RTC_CLK_SRC_CAL_CYCLES`). RC_SLOW runs faster in the cooling chip: the
  IDF's count was 2,870 ppm long.
- Our drift model added to that. It assumed that the oscillator runs fast when warm, the opposite of what it does
  here.
- The model also nudged the clock every 10 minutes while the crystal kept it, and rescaled restarts.
- Its NTP learner blended the error it found as if it were the model's scale, so a clock that was right pulled the
  scale down.
- A boot that had lost the time stored no usable anchor, so each restart before the next sync or sleep set the clock
  back to the epoch in NVS.

## The clock now

An anchor in RTC memory: the wall clock and the raw counter (`rtc_time_get()`) read together. After a reset or a sleep
the clock is the anchor plus the ticks since. Awake it is only moved along: every 10 minutes, and at `esp_restart()`.

A sleep's ticks become time with the calibration that the next boot takes anyway, times a fixed rate. A timer wakes
the X4 every 5 minutes of a sleep (`kSleepStretchS`): that boot takes the clock up, anchors it again and goes back to
sleep, first thing in `setup()`, with the screen as it is (`HalPowerManager::sleepOnAfterClockTimer()`). It does two
things:

- **It follows the temperature.** RC_SLOW runs faster in the cold: its calibration fell from 3,564,000 to 3,455,000
  while the chip's sensor went from 22.8 to 3.8 degrees, about 1,600 ppm per degree. One reading at the end of a night
  would put the last temperature on all of it.
- **It averages the scatter.** A single calibration (576 cycles) was 186 ppm long on average over 15 sleeps, with a
  scatter (sd) of 469 ppm. 1 ppm is 0.0864 s a day.

The rate takes out the 186 ppm. Each NTP sync after at least 6 hours of deep sleep trims it by a quarter of what the
sleeps since the last one were off (`learnSleepRate()`).

The hard case is a reader carried from a warm room into the cold: each stretch is converted at its colder end and
comes out short. On battery, from a room to just above freezing (the chip's sensor fell from 21.8 to 5.8 degrees in 20
minutes), a test build that read every 3 minutes lost 0.97 s in 32 minutes. The other rows convert the same ticks with
fewer readings:

| One reading every | Error over the 32 minutes |
|---|---|
| 3 minutes (as run) | -512 ppm, 0.97 s |
| 6 minutes | -779 ppm |
| 9 minutes | -1,214 ppm |
| 15 minutes | -2,656 ppm |
| 30 minutes | -4,123 ppm |

Taking the mean of the readings at both ends of a stretch was no clear gain (+619, +503 and -278 ppm for the first
three rows).

With this code and the stretch set to 20 seconds, on USB, the X4 slept on through five timer wakes and woke at the
first press of the power button: 25 ms slow after 111 s, and no flicker on the sleep screen.

At a steady temperature, 96 stretches of a night bring the scatter down to about 50 ppm if their errors are
independent, 1.4 s in 8 hours. The rate itself is known to about 120 ppm (15 sleeps), 3.5 s in 8 hours, until the NTP
syncs have trimmed it.

**Cost:** a timer wake takes the clock up about 55 ms after the timer, then goes back to sleep: under 0.1 s awake, 96
times in 8 hours. The current was not measured. Use Clock itself holds the chip's supply up.

**Not corrected:** light sleep, where the IDF's count came out 126 ppm long in two runs of 5 minutes: 0.9 s for two
hours of reading.

## Why not RC_FAST/256

The first version put the counter on RC_FAST/256 for the sleep and read that oscillator once at the wake. At room
temperature it was the better clock: 20 sleeps of 30 minutes gave a mean of +37 ppm, sd 157, 1.3 s in all after 10
hours; an hour on battery gave +98 ppm. In the next hour, just above freezing, the clock lost 20 min 46 s. The counter
had made 66 % of the ticks that its speed at the wake called for, and that speed itself was right (0.9 % from the
room's). So it is the sleeping chip in which the oscillator falls behind, probably on the RTC regulator's lower
voltage there. No reading awake can show that. At which temperature it begins is not known.

## When the time is lost

The counter and the anchor go with the power: Use Clock off on battery, an empty battery, the reset button. The clock
then starts at the epoch stored in NVS at the last sleep or sync. That is a lower bound, good for certificate dates
and file dates, and no time of day: `HalClock::isTimeOfDayKnown()` is false, and the clock shows "--:--", until NTP or
a client sets it.

A new firmware image may keep the snapshot at another address, as the linker places it, and an older one has another
layout. The boot then takes the IDF's own clock. Two restarts that lost the snapshot on purpose moved it by 8 and 16
ms. Flashing a test image over USB moved it by 0.3 to 29.5 s in four tries; why is not known.

## Not measured

- Another X4. The learner is there for it.
- A whole night with the finished code, and the current of a timer wake.
