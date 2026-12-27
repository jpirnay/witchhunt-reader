# X3: one full sync when the panel has come to rest

Issue #1180. Owner's decision, 2026-12-26: for 2.60 rc3, only while the reader is awake.

## Why

Thorough full refresh (#1225) makes every clean of a menu or screen change a full sync. On the owner's X3 that was not
enough: after a stretch of heavy use the glass mottled again within minutes of a full sync, the text of earlier pages
showing through. Test runs on 2026-12-26 (about 90 refreshes in 9 minutes, then one of these, then Home):

| Full sync after the load | Glass |
|---|---|
| at once, clock on | mottled again within 7 minutes |
| at once, clock off, no refresh at all after it | mottled 6 minutes later |
| after 12 minutes: Screen Repair, 13 syncs | clean, watched for 10 minutes |
| after 15 minutes: sleep and wake, one sync | clean, watched for 10 minutes |
| after about 30 minutes: a restart, one sync | clean, watched for 15 minutes |

One reader, one run each. So a sync lasts when the panel has rested before it. The physical cause is not known.

## What

After 30 or more refreshes with no 15-minute rest between them, and then 15 minutes without a refresh, the screen on top
is shown again with one full sync. Then the count starts anew.

- The clock's minute frames count neither as use nor against the rest.
- On any screen that lets the loop idle: Home, menus, a book's page. Not on a screen that counts as busy
  (`preventAutoSleep()`), under a held key, or while a frame is drawn or on its way.
- It follows the Thorough full refresh setting. No setting of its own.
- 30 is a choice, not a measured limit. Too low costs a flash of about 2 s on a reader nobody is using.

## Approaches

1. **Only while awake (chosen).** Small, and no change to sleep. It helps an X3 whose Time to Sleep is longer than 15
   minutes or Never; at the default of 10 minutes the reader sleeps first.
2. **On the sleep screen too.** After heavy use the X3 would stay on behind the sleep picture for 15 minutes, refresh it
   and then switch off: it cannot wake itself, since sleep cuts its power on battery. It reaches every X3, but changes
   the way into sleep and the wake press in that window, late in a release. To be decided after 2.60, once it is known
   whether a sleep picture drawn right after heavy use mottles.
3. **A timer without a count of use.** Every idle reader would flash after 15 minutes, used heavily or not.

## How

- `src/PanelRest.h`: the rule, pure and host-tested (`test/panel_rest/`).
- `GfxRenderer::refreshesCounted()`: B/W frames shipped, without the clock's.
- `refreshRestedPanel()` in `main.cpp`, in the loop's idle branch. It asks for the sync and then goes the way Force
  Refresh goes: a reader draws its page again, another screen has its frame shown again. Where the display does not know
  that frame (a buffer back from a lend), the screen draws itself: nobody asked for this refresh, so it must not flash an
  older screen.
- `HalDisplay`: a sync asked for with `requestResync()` now also reaches the paths a reader's page takes. Nothing asked
  for one there before, so the reader's own cleans stay the plain `_half`.
- `powerOffPanelWhenIdle()` also looks at the frames shipped: this refresh follows no input and no render pass, and the
  panel would have stayed powered.
