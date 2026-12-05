# Sleep-events detour: a press wakes, failed joins back off

Status: approved by the maintainer (2026-12-05). Plan: docs/superpowers/plans/2026-12-05-sleep-events-detour.md.

## Why

On the X3 and X4 (`HalCapabilities::sendsSleepEventsFromCleanBoot()`), a sleep paints the sleep screen, restarts,
joins the last saved Wi-Fi to send plugin events (`sendSleepEventsThenSleep`, `src/main.cpp`), and restarts into deep
sleep. A plugin that asks for a connection at `sleep.enter` (`monthwallpaper` on the maintainer's X3) makes this happen
on every sleep. Seen on the X3, 2026-12-04:

- With the last network out of range, the join waits its full 10 s. Deep sleep came ~14 s after the sleep screen
  (sleep screen 23:54:13, join timed out 23:54:25, deep sleep 23:54:27). Nothing reads the power button meanwhile: a
  press there is lost and the next press wakes, so power seemed to work every second time. The wake ring
  (`/.crosspoint/bootdiag.bin`) held no refused wake for those presses.
- Every sleep retried the same missing network, and nothing on the device said so.

## Goals

1. A press during the events boot that matches the configured wake gesture wakes the device, as a wake from deep
   sleep does: the book's page or Home.
2. The sleep join gives up as soon as Wi-Fi reports the network missing.
3. After 3 failed sleep joins in a row, the next wake shows one popup, and later sleeps join at most once an hour until a
   join succeeds.

## Non-goals

- The boot after the events (~1.5 s before deep sleep): every sleep has a final second like it.
- The S3 boards: they join before the sleep screen, under a "connecting" popup, so they do not look asleep.
- A press made and released while a request or download is in flight: it is seen only if still held when the request
  returns (approach A below).
- A status line on the Plugins page.

## Anti-goals

- A stray tap waking the device: the press must match the configured wake gesture.
- The gesture that started the sleep waking the device again.
- Events lost: a cancelled send leaves the queue as a failed join does, for the next connection.

## Approaches

**The press.**

- **A, chosen:** check the button where the events boot already waits: the join loop (every 100 ms) and between
  requests. It covers the out-of-range case completely, where the 10 s join is the whole window. The maintainer judged
  it good enough.
- **B:** sample the button every 10 ms on a timer for the whole events boot, so that no press is missed, even during a
  download. It needs a timer and the boot gate's gesture logic moved into a shared piece. The extra coverage was not
  worth that.

**The failed join.**

- (a) Give up fast and show a popup after 3 failures, but keep trying at every sleep. Every sleep away from the
  network still pays for the join and two restarts.
- **(b), chosen:** (a), plus after 3 failures in a row a sleep joins at most once an hour, until a join succeeds.
  Delivery resumes on its own within an hour of coming home.
- (c) A line on the Plugins page only. Quiet, but the user learns of it only by looking.

## Design

**Press during the events boot (PR 1).**

- *A fresh press only.* Just before restarting into the events boot, the first pass records in RTC memory whether the
  power button is released. If it is not, the events boot must see a release before any press counts, so that a long
  sleep hold does not wake the device again.
- *Where it is read.* `joinForSleepEvents` checks the pin on every pass of its loop. `plugin_events::drain` gets an
  optional stop check, called before each request.
- *What counts.* A pressed pin is judged by the boot gate's rule, `wakeGestureFromSettings()` and
  `CrossPointSettings::wakeHoldFor(0)`, with the hold counted from when the press was first seen. The gate's
  classification is shared, not written a second time: `HalGPIO::verifyPowerButtonWakeup` takes the press's origin, or
  calls a helper that does.
- *The wake.* Wi-Fi goes off and the queue stays as it is. `restartKeepingFlashArea()` restarts with no silent-reboot
  target, so the next boot routes exactly as a deep-sleep wake does. `APP_STATE` and the saved wake page were written
  by the first pass, and a non-silent boot arms the leftover-press latch, which swallows the still-held press. One
  log line names the wake. The wake ring's format is unchanged: the first pass's sleep record ends as "did not sleep",
  which is true.

**Join back-off and notice (PR 2, opened after PR 1 merges).**

- *Fail fast.* `joinForSleepEvents` returns on `WL_NO_SSID_AVAIL` or `WL_CONNECT_FAILED`; 10 s stays the bound. How
  soon the X3 reports a missing network is measured on the device before this is relied on.
- *State, in NVS.* NVS survives the X4's latch cut and the X3's battery power-ons. It holds the failures in a row, the
  time of the last try, and whether a notice is pending.
- *The policy.* A pure function in `PluginEventCore.h`, host-tested: a sleep joins when there are fewer than 3 failures
  in a row, or an hour has passed since the last try by the trusted clock (`plugin_events::trustedEpoch()`), or, with
  no trusted clock, at every 10th sleep. Any drain resets the failures, since a drain runs only on a live connection
  (a sleep join, the network picker, File Transfer).
- *The notice.* The 3rd failure in a row marks the notice pending. The next boot that shows a screen draws one popup
  over it (`GUI.drawPopup`, a new `tr()` string naming the network), for example: "Plugin events could not reach
  <network> at the last 3 sleeps. Sleep tries once an hour until it can." Then the notice is cleared.
- *All boards.* The S3 sleep join shares `joinForSleepEvents`, so the fail-fast and the back-off apply there too.

**Docs.** `docs/sd-plugins.md`, the "When it is sent" and "X3 and X4" paragraphs.

## Verification

- Host: the back-off policy in `test/plugin_events`, and the press classification with an origin, wherever the shared
  code lands.
- X3, watched, with the last network out of range:
  1. A press during the join wakes the device to the book page, from a reader sleep, and to Home from a Home sleep.
  2. A sleep hold kept down through the restart does not wake it.
  3. A short tap, with long-hold wake configured, does not wake it.
  4. Three sleeps give one popup on the next wake. The next sleep reaches deep sleep in about 2 s.
  5. The time to give up on the missing network.
- X4: case 1 once.

## Left to the builder

The NVS namespace and keys, where the popup is drawn after the first screen, the string's exact wording and its
translations (per the i18n conventions), and how the stop check is passed to `drain`.
