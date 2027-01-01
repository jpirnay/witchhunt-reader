---
title: Touch Gestures
---

# Touch Gestures

For readers with a touchscreen — the **Xteink X4 Pro**, the **LilyGo T5S3**, the **Murphy M3**, the
**BOOX Picco** and the **EEGO A4**. The X3, X4 and X4 Classic have no digitiser and none of this applies to them.

Everything here can be changed. The zones are fixed, but what each one *does* is a
setting: **Settings → Controls → Gesture actions**. To see the zones and your own
current assignments on the device itself, open **Settings → Controls → Gesture
overview** — that page is generated from your live settings, so it is always right,
and it is the authority if this document and your device ever disagree.

---

## 1. The reading screen

### Tap and hold zones

The page is divided into three columns. The outer columns turn pages over their whole
height; the middle column is split into three. Four small corner squares sit on top of
the grid and answer only to a **hold**, never a tap — so no tap changes meaning.

```
 +-----+---------------------+-----+
 |[TL] |        Top          |[TR] |
 +-----+---------------------+-----+
 |     |                     |     |
 | Prev|       Centre        | Next|
 | page|                     | page|
 |     |                     |     |
 +-----+---------------------+-----+
 |[BL] |       Bottom        |[BR] |
 +-----+---------------------+-----+
```

| Gesture | Default |
| --- | --- |
| Tap left column | Previous page |
| Tap right column | Next page |
| Tap centre | Reader bars (More opens the reader menu) |
| Tap the status bar | Reader bars, before the column test (TapZones::statusBandFor) |
| Tap top / bottom | *(nothing — reserved for vertical gestures)* |
| Hold a link | The same as tapping it: a note opens in the footnote sheet, any other link is followed |
| Hold a word | Dictionary: looks that word up (Long tap on text) |
| Hold left / right column | Previous / Next chapter |
| Hold centre | Dictionary |
| Hold bottom | Toggle bookmark |
| Hold top | *(nothing)* |
| **Hold top-left corner** | **Toggle reading light** |
| Hold other three corners | *(nothing — free for you to assign)* |

The corner squares are one eighth of the screen's shorter side, so they are square and
the same physical size whichever way you hold the device.

A hold on a link or a word goes to the link or the word, not to the zone around it; the
corners still go first. A hold on a margin, a blank line or a picture is the zone's.
**Long tap on text** is its own row under **Gesture actions**: set it to *Zone's action*
and a hold on a word does what its zone does. With no dictionary chosen, a hold on a word
is the zone's as well.

> The reading light is the one control the brightness swipes cannot reach. Swiping down
> only dims to a minimum, and swiping up on an unlit screen turns the light *on* — so
> turning it **off** needs its own gesture, and a corner hold is deliberate enough not
> to fire while you shift your grip.

| Tap / hold zones (`Gesture overview`, 1 / 3) | Reader bars (opened by tapping the status bar or centre) |
| --- | --- |
| <img src="images/touch/gesture-overview-taps.png" width="220" alt="Gesture overview page 1 of 3 on a BOOX Picco showing Tap / hold zones and the four corner squares."> | <img src="images/touch/status-bar-bars.png" width="220" alt="Reader bars opened over Moby-Dick on a BOOX Picco after tapping the status bar, with the reading light sun icon beside the bookmark star in the top bar."> |

### Swipe zones

Vertical swipes are decided by **where your finger starts**, not where it ends. Put
your finger on the control you want, then move — you never have to judge distance.

```
 +---------------------------------+
 |    top edge: reading light      |
 +---------+-------------+---------+
 | Bright- |  (vertical  | Warmth  |
 |  ness   |   nothing)  |  ↑ / ↓  |
 |  ↑ / ↓  |             |         |
 | < 10p > |  < page >   | < 10p > |
 +---------+-------------+---------+
 |   bottom edge: reader bars      |
 +---------------------------------+
```

| Gesture | Default |
| --- | --- |
| Swipe **down** from the top edge | Reading light panel |
| Swipe **up** from the bottom edge | Reader bars |
| Swipe up / down in the **left edge** column | Light brighter / dimmer |
| Swipe up / down in the **right edge** column | Light warmer / cooler |
| Swipe **sideways** inside the left (back) column | Skip 10 pages back |
| Swipe **sideways** inside the right (forward) column | Skip 10 pages forward |
| Swipe left / right elsewhere | Next / Previous page *(in Swipe or Tap Zones + Swipe reading mode)* |

The left and right columns stop short of the top and bottom bands, so a swipe starting
in a corner cannot mean two things at once.

A vertical swipe down the **middle** of the page does nothing on purpose — it stops a
thumb resting mid-page from dimming the screen.

The ten-page skips read as one rule with the taps beside them: the left column already
means *back*, so a tap there goes back one page and a sideways flick in either direction inside
that column goes back ten (matching **Swipe sideways, left zone** and **Swipe sideways, right zone**).
Every gesture above is the default and can be amended individually under **Settings → Controls → Gesture actions**.

| Swipe zones | Reading light drawer (swipe down from top edge) |
| --- | --- |
| <img src="images/touch/swipe-zones.svg" width="300" height="329" alt="Reading page swipe zones diagram."> | <img src="images/touch/light-panel.png" width="220" height="366" alt="The Reading light drawer pulled down over Moby-Dick on a BOOX Picco showing the Brightness and Warmth bars, the light and Dark Mode switches, and buttons for sleep, page rotation, Auto-Rotate, Touch Lock and a full refresh."> |

### Two fingers

Only on devices whose touch controller reports more than one finger: the X4 Pro and the T5S3
(GT911), the EEGO A4 (GSLX680) and the BOOX Picco (TMA525C, whose finger limit the firmware reads from the controller at
boot; `HalGPIO::supportsMultiTouch()`). The Murphy M3's CHSC6x reports one finger.

| Gesture | Default |
| --- | --- |
| Pinch in / out | Smaller / Larger text |
| Rotate clockwise / anticlockwise | Change orientation forward / back |

<img src="images/touch/gesture-overview-two-fingers.png" width="220" alt="Gesture overview page 3 of 3 on a BOOX Picco showing two-finger pinch and rotate actions.">

---

## 2. Everywhere else

Outside a book, **taps belong to whatever is on screen** — a row, a cover, a keyboard
key, a button hint. Swipes are interpreted as gestures, and so are the four corner
**holds**: they are small and at the extremities. A hold elsewhere belongs to the screen:
a book on Home and a row or cover in the Library open their options menu, and a button
hint does what holding that button does. Where a corner lies over one of them, the corner
goes first.

So the top-left corner hold turns the reading light on and off **on every screen**, not
just while reading. One gesture, one meaning, wherever you are.

**Double-press the Power button** for the same thing without touching the screen at all
(the default on the X4 Pro, T5S3 and EEGO A4). Sleeping requires **holding** Power: by default, a
single short press is ignored on the X4 Pro, T5S3 and EEGO A4, and acts as Confirm on the BOOX Picco
(where double-press Power is Back and the slide switch toggles the light). The Murphy M3 has
no separate Power button and holds Confirm to sleep by default. All Power and Confirm button
actions are defaults and can be amended individually under **Settings → Controls → Button Actions**.
This is the route to reach for in the dark: no overlay can cover a physical button, and it
works on every screen.

| Gesture | What it does |
| --- | --- |
| Tap a row, cover, folder or button hint | Open / activate it (or select first, then tap again, when **Tap Action** is set to *Select, then activate*) |
| Hold a book on Home | Open its options menu: open, mark as read, details, remove from recents and more. In every theme, on the card, the carousel's covers and the Also reading row |
| Hold a row or cover in the Library | Open its options menu |
| Hold a button hint | The same as holding that button |
| **Hold the top-left corner** | **Toggle reading light** — the same as in a book |
| Swipe up / down over a list | Page the list |
| Swipe **down from the top edge** | Reading light panel (swipe **up** anywhere on it, or tap below it, to close) |
| Swipe **in from the left edge** | Back, as the Back key does (not on Home, a slider, the keyboard or the light panel) |

> The T5S3 has a **Down** key but no **Up** key, so paging a list *backward* has no
> physical button there. Swiping down over the list is how you do it, and it works on every
> touch board, including the **X4 Pro**, **BOOX Picco**, **Murphy M3** and **EEGO A4**,
> which all have both **Up** and **Down** keys.

---

## 3. Per-board differences

| | X4 Pro | T5S3 | Murphy M3 | BOOX Picco | EEGO A4 |
| --- | --- | --- | --- | --- | --- |
| Top edge, swipe down | Reading light | Reading light | Reading light | Reading light | Reading light, on units that have one |
| Bottom edge, swipe up | Reader bars | Reader bars | Reader bars | Reader bars | Reader bars |
| Right edge, swipe up/down | Light warmer / cooler | *(free — single-channel light)* | *(free — single-channel light)* | Light warmer / cooler | Light warmer / cooler |
| Physical keys | Up, Down, Power | Down, Power | Confirm, Up, Down | Up, Down, Power, slide switch | Up, Down, Power |
| Back / Confirm | Home key: hold / tap | Home key: hold / tap | Confirm key: press twice / press | Power: press twice / press | Home key: hold / tap |
| Two fingers | Yes | Yes | No | Yes | Yes |

On a touchscreen board **without** a reading light the two vertical edges swap roles:
the top edge becomes the reader bars (there being no light panel to put there) and the
bottom edge returns Home.

---

## 4. Turning it off

- **Settings → Controls → Touch Page Turn** chooses how touch turns pages: *Off*,
  *Tap Zones*, *Swipe*, *Tap Zones (Inverted)*, or *Tap Zones + Swipe* (both). It governs
  page turns only — the reader bars and the light stay reachable, so switching page turns
  off while reading with a palm on the glass does not strand you.
- **Settings → Controls → Touch Navigation** silences touch outside the reader.
- **Settings → Controls → Touch Lock** silences touch everywhere, books included: page turns,
  the reader bars and gestures. Only the light panel still answers, to the swipe down from the top
  edge on any screen, and everything in it works. The keys keep working, the Home key too.
  Switch it off with the crossed-out hand in the light panel (black while the lock is on), the
  same row, a key bound to **Toggle Touch Lock**, or on the BOOX Picco
  the slide switch set to *Touch* (**Settings → Controls → Slide Switch**): on is touch on,
  off is Touch Lock.
- **Settings → Controls → Tap Action** chooses whether a tap on a list row opens it straight
  away (*Activate immediately*, the default) or selects it first (*Select, then activate*).
- Any single gesture can be set to **Ignore (do nothing)** in *Gesture actions* to switch
  just that one off. That is how the centre tap for the reader bars is turned off: bind
  **Tap centre** to *Ignore*. There is no separate switch for it — the swipe up from the
  bottom edge, a tap on the status bar and the Confirm button all still reach the bars.

---

## 5. If a gesture does nothing

1. Open **Settings → Controls → Gesture overview** and check what that zone is actually
   assigned to. A gesture showing *Built-in* does whatever the reader would have done
   anyway, which for most zones is nothing.
2. A vertical swipe must **start** in the edge column or band it belongs to. Starting
   mid-page is unassigned by design.
3. A swipe needs about 60 px of travel to register as a swipe rather than a tap.
4. Light and warmth actions disappear on boards without that hardware, and two-finger
   actions on controllers that report a single finger. The overview page only ever shows
   what your board can do.

---

## See also

- [Touch Architecture](contributing/touch-architecture.md) — the developer-facing account of
  how touch input works and why each default was chosen.
