[← User Guide](../../USER_GUIDE.md) · [Getting Started](getting-started.md) | [Home & Library](home-and-library.md) | [Reading](reading.md) | **Controls & Touch** | [Transfer & Sync](transfer-and-sync.md) | [Languages & Fonts](languages-and-fonts.md) | [Settings](settings.md) | [Troubleshooting](troubleshooting-and-limitations.md)

# Buttons, Touch, Remotes & Reading Light

This guide covers every way you control the device: customising physical buttons, pairing a Bluetooth LE page-turn remote, tilt page turns, the BOOX Picco slide switch, all touch controls and gestures, and the reading light.

For the default button map of each hardware model, see **[Supported Devices & Button Layouts](getting-started.md#supported-devices--button-layouts)**.

## On this page

- [Physical Buttons & Hardware Controls](#physical-buttons--hardware-controls)
  - [Remap Front Buttons](#remap-front-buttons)
  - [Button Actions](#button-actions)
  - [Power Off](#power-off)
  - [Page Turn Buttons (RTL Follow Book)](#page-turn-buttons-rtl-follow-book)
  - [Button Actions Overview](#button-actions-overview)
  - [Slide Switch (BOOX Picco)](#slide-switch-boox-picco)
  - [Tilt Page Turn (X3, X4 Classic, BOOX Picco)](#tilt-page-turn-x3-x4-classic-boox-picco)
- [Bluetooth LE Remote](#bluetooth-le-remote)
- [Touch Controls](#touch-controls)
  - [The Two Master Switches](#the-two-master-switches)
  - [Menus, Lists and Everything Outside a Book](#menus-lists-and-everything-outside-a-book)
  - [The Reading Page: Taps and Holds](#the-reading-page-taps-and-holds)
  - [The Reading Page: Swipes](#the-reading-page-swipes)
  - [Corners, and Two Fingers](#corners-and-two-fingers)
  - [Per-Device Differences](#per-device-differences)
  - [Turning Touch Off](#turning-touch-off)
  - [If a Gesture Does Nothing](#if-a-gesture-does-nothing)
- [Reading Light](#reading-light)

---

## Physical Buttons & Hardware Controls

All button, remote, tilt and touch settings live under **Settings → Controls** (and reading light settings under **Settings → Display → Reading light**).

### Remap Front Buttons

Under **Settings → Controls → Remap Front Buttons**, you can reassign the physical function of each bottom-edge button. The screen prompts for the four roles in turn (**Back**, **Confirm**, **Left**, **Right**): press the physical front button you want for each role (a button already assigned to an earlier role cannot be picked twice). Once all four are assigned, the new layout saves and exits. Press side **Up** at any point to reset immediately to the default layout, or side **Down** to cancel without saving.

<img src="../images/settings/remap-buttons.png" width="240" height="360" alt="The Remap Front Buttons screen on an Xteink X3 prompting to press a front button for Back, Confirm, Left and Right, with notes that Side button Up resets to default and Side button Down cancels.">

### Button Actions

Under **Settings → Controls → Button Actions** (one submenu per logical button: Back, Confirm, Left, Right, Up/Page Back, Down/Page Forward, Power), you can independently configure the **Short Press**, **Double Press**, and **Long Press** action for every button.

Available actions include:

- **Navigation & reading:** page forward/back, skip 10 pages, next/previous chapter, open TOC, open bookmarks, toggle bookmark, footnotes, dictionary, open reader bars (what a short **Confirm** opens in a book), open reader menu, quick overrides, exit reader, go home, back, confirm.
- **Display & typography:** force refresh, force fast refresh, toggle bionic reading, cycle font size, larger/smaller text, next profile (see [Reading Profiles](reading.md#reading-profiles)), cycle orientation (either direction), toggle Dark Mode.
- **Sync, hardware & tools:** KOReader sync, Sync Time (sets the clock over Wi-Fi from any screen; **Back** then returns to the book you were in, or to Home), toggle touch navigation, toggle touch lock, toggle Bluetooth remote (on a device with Bluetooth; switching it on with no remote paired opens the pairing search), toggle auto page turn (an EPUB book turns its pages by itself every **Auto Turn (Seconds)**, set in the reader menu; the same action, **Confirm** or **Back** stops it), take screenshot, sleep, power off (see [Power Off](#power-off)), ignore.
- **Reading light** *(devices with a light)*: toggle reading light, light brighter, light dimmer, open the light panel — plus light warmer and light cooler on a device with a warm/cool light.

An action that switches on or off something the screen does not show (auto page turn, touch navigation, touch lock), from a key or a gesture, says what it did in a short message near the top of the screen, such as "Touch Lock: On", for two seconds, or until the screen's next change (a page turn, a move in a list) if that comes sooner.

A key with a double press action waits a third of a second after its release, in case a second press follows, before it does its short press. A key whose double press skips 10 pages the way its short press turns one (Left and Right, by default) does not wait: it turns the page as soon as it is released, and a second press inside that third of a second skips the other nine pages.

### Power Off

**Power Off** is an action for any button or gesture, and **Settings → Display → Power Off on Timeout** does the same when **Time to Sleep** runs out. Your page and your sleep screen are kept as in sleep. What it does depends on the device:

| Device | Power Off | Turning on again |
|---|---|---|
| Xteink X4 | Cuts the battery off. Sleep does too, unless **Use Clock** is on; Power Off lets go of that clock. | Power |
| LilyGo T5 S3 | Cuts the battery off | The **PWR** key or a USB cable; not BOOT, which only ends a sleep |
| BOOX Picco | Cuts the battery off, on units whose charger can do that | Hold **Power** for about two seconds (a short press does nothing), or a USB cable |
| Xteink X3, X4 Pro and X4 Classic, Murphy M3, EEGO A4 | Has no switch for it: the same deep sleep as **Sleep** | As from sleep |

With a USB cable in, the T5 S3 and the Picco go to sleep instead, so that they go on charging.

### Page Turn Buttons (RTL Follow Book)

**Settings → Controls → Page Turn Buttons** chooses between **Follow Book** (default) and **Fixed**.

In a book whose pages turn right to left (a vertical book, or a Hebrew, Arabic, Persian or Urdu book), **Follow Book** makes the **Left** and **Right** buttons follow the page: Left shows the next page and Right the previous one. Every direction-bound action you gave to Left or Right (short, double and long press: page back or forward, 10 pages back or forward, previous or next chapter) swaps the same way, and so do the actions of the left and right swipe zones on a touch device. Other actions, and the Up and Down buttons, never change. **Fixed** keeps Left as back and Right as forward in every book. The setting does not touch the taps, page swipes and progress bars, which follow the page.

### Button Actions Overview

**Settings → Controls → Button Actions Overview** opens a read-only overview screen showing the current short/double/long press mapping for every button at a glance.

<img src="../images/settings/button-actions-overview.png" width="460" height="307" alt="The Button Actions Overview screen on an Xteink X3, held sideways: a table listing Power, Back, Left, Right, Up, Down and Confirm buttons with their Short, Double and Long press actions.">

### Slide Switch (BOOX Picco)

Under **Settings → Controls → Slide Switch** *(BOOX Picco only)*, choose what the physical slide switch on the left edge turns on and off: **Reading Light** (default), **Dark Mode**, **Nothing** or **Touch** (off is **Touch Lock**). Its position counts at start-up and each time it moves; in between, the light, Dark Mode and Touch Lock can still be changed on the screen.

### Tilt Page Turn (X3, X4 Classic, BOOX Picco)

Under **Settings → Controls → Tilt Page Turn** *(X3, X4 Classic and BOOX Picco)*, turn pages with a quick flick of the device: tilt it and bring it back.

- **Tilt Page Turn**: "ON" / "OFF"
- **Tilt Direction**: "Left / Right" (default), a twist that moves the right or the left edge away from you; or "Forward / Back", the top edge tipped away from you (forward) or toward you (back). Both follow the reading orientation.
- **Tilt Right / Forward**: what a flick to the right, or forward, does: "None", "Next Page" (default), "Prev Page"
- **Tilt Left / Back**: what a flick to the left, or back, does: "None", "Next Page", "Prev Page" (default)

<img src="../images/motion/tilt-page-turn.png" width="360" height="205" alt="The Tilt Page Turn settings on an Xteink X3: Tilt Page Turn switched on, Tilt Direction Forward / Back, Tilt Right / Forward Next Page, Tilt Left / Back Previous Page.">

---

## Bluetooth LE Remote

Under **Settings → Controls → Bluetooth Remote**, a Bluetooth LE page turner (a remote that works in a keyboard mode: arrows, Page Up/Down, Space, Enter, or the volume keys) turns pages as **Page Forward** and **Page Back** do, so your button actions apply to it, its long press included.

Remotes made for video apps work too, if they use Bluetooth LE. Their arrow keys send the swipe of a finger: right and down turn forward, left and up turn back. Keys that send a tap (a camera key, for example) do nothing until you teach them under **Remote Keys**.

The screen has:

- **Bluetooth Remote**: on or off; underneath, what the remote is doing ("Searching...", "Connecting...", its name once linked, "Paused while Wi-Fi is on"). Switching it on with no remote paired yet opens **Pair a Remote**.
- **Pair a Remote**: a search of 15 seconds. Wake your remote (press one of its keys, or put it in pairing mode) and choose it from the list.
- **Paired Remotes**: the remotes this device knows; choose one to forget it (with the keys taught to it).
- **Remote Keys** (while a remote is linked): teach the linked remote which of its keys does what, for a remote whose keys the reader does not know, or turns the wrong way. Choose **Next Page**, **Previous Page**, either of them with **(Long Press)**, **Confirm** or **Back**, then press the remote's key within 15 seconds. A taught key presses that button, so your button actions apply to it as well; the remote's other keys that pressed the same button stop doing so, and the list shows **Default** where nothing is taught. **Use the Default** on a key's screen, or **Use the Default Keys** for all of them, undoes it. The keys are kept per remote, in `/.crosspoint/ble-remotes.bin` on the card.
- **Swap Remote Keys**: for a remote whose keys turn the wrong way. It turns round only the keys the reader knows by itself, not taught ones.

<img src="../images/ble/bluetooth-remote.png" width="180" height="300" alt="The Bluetooth Remote screen on a BOOX Picco: the Bluetooth Remote switch, off, then Pair a Remote, Paired Remotes with 0, Remote Keys (Teach the reader your remote's keys) and the Swap Remote Keys switch (For a remote that turns the wrong way).">

**How it behaves while reading:**

- A paired remote reconnects on its own. It keeps turning pages while the book syncs with KOReader in the background; on the LilyGo T5 S3, which has less memory, the remote is away for the few seconds of each sync and reconnects after it.
- **On the X3 and X4**, the remote works in a book and on this screen only: its memory is the screen's second buffer, which Home and the other screens need. In a book it comes on once the page is up. When a chapter is laid out for the first time, or a book opened again, the remote is away until the chapter is laid out and a few seconds more (about 9 seconds from the key press on the X3 for a chapter of 80 pages), and reconnects on its own; keys pressed in that time are lost. While it is on, text is drawn without its grey edges (Text Anti-Aliasing).
- **Wi-Fi coexistence:** On the X3 and X4 the radio is off whenever Wi-Fi is on (a KOReader sync, File Transfer, the OPDS browser, an update); elsewhere it is off while a Wi-Fi screen is open.
- **Idle & sleep:** After two minutes with no remote linked it stops until you open a book, press a key in one, or open this screen. A remote that has been away for a minute or so may have gone to sleep: press one of its keys to wake it (a Free2 still turns the page with that key once it has reconnected). Remotes that use Bluetooth Classic only (a Free2 on its phone firmware, for example) cannot link: these boards have Bluetooth LE alone.

---

## Touch Controls

*Applies to the touch devices only — the **LilyGo T5 S3 Pro**, the **Xteink X4 Pro**, the **Murphy M3**, the **BOOX Picco** and the **EEGO A4** (and the experimental Sticky). The X3, X4 and X4 Classic have no digitiser, nothing in this section appears in their Settings, and the code behind it is not even built into their firmware.*

Touch is an addition to the buttons, never a replacement: every button still does exactly what it did, and everything described here can be switched off.

Two things are worth knowing before the tables:

- **What each zone does is a setting; where the zones are is not.** Every gesture below can be reassigned under **Settings → Controls → Gesture actions**, using the same list of actions a physical button offers.
- **The device can show you its own answer.** **Settings → Controls → Gesture overview** draws the zones with *your* current assignments in them. It is generated from your live settings, so it is right even when this page is out of date — trust it over this text.

### The Two Master Switches

Both live under **Settings → Controls**, beside **Touch Lock**, which turns all touch off, books included (see **[Turning Touch Off](#turning-touch-off)**):

| Setting | Governs | Default |
| --- | --- | --- |
| **Touch Navigation** | Everything **outside** a book: list rows, book covers, the home menu, the settings tabs, the on-screen button hints, the edge gestures | On |
| **Touch Page Turn** | The **reading page** itself: how touch turns pages | Tap Zones |

They are separate on purpose. Turning off page-turn taps so a resting thumb cannot flip a page should not also stop you tapping a book in the library, and vice versa.

Neither can strand you:

- With **Touch Page Turn** off, the reader bars (and through them the reader menu) are still reachable — by the swipe up from the bottom edge, by the centre tap, by a tap on the status bar, and by the Confirm button.
- With **Touch Navigation** off, the menus are button-only. On the **X4 Pro**, **LilyGo T5 S3** and **EEGO A4**, Back and Confirm come from the capacitive Home key, which the firmware feeds in as *button* presses below the level this setting acts on. On the **Murphy M3** (Confirm / double-press Confirm) and **BOOX Picco** (Power / double-press Power), those physical buttons serve as Confirm and Back by default (and can be amended individually under **Settings → Controls → Button Actions**).

| Controls (touch settings) | Gesture actions |
| --- | --- |
| <img src="../images/touch/touch-settings.png" width="220" height="366" alt="Settings → Controls on a BOOX Picco showing Touch Lock, Touch Navigation, Tap Action, Touch Page Turn, Slide Switch, Gesture actions, Tilt Page Turn, Button Actions Overview and Gesture overview."> | <img src="../images/touch/gesture-actions.png" width="220" height="366" alt="Settings → Controls → Gesture actions on a BOOX Picco listing Swipe, Tap and Long tap gestures with their assigned actions."> |

### Menus, Lists and Everything Outside a Book

Outside a book, **taps belong to whatever is on screen** — a row, a cover, a keyboard key, a button hint. Only swipes and corner holds are treated as gestures there.

**One tap opens a row.** A tap on a list row opens it, as on a phone. If you would rather a mis-tap cost one more tap than an action to undo, set **Settings → Controls → Tap Action** to *Select, then activate*: the first tap then *moves the highlight* to the row and stops, and a second tap on the highlighted row opens it. A reader set up before 2.55 keeps the choice it had saved.

**Tabs are a single tap.** Tapping Display / Reader / Controls / System in Settings, Navigation / Settings / Sync / Tools in the reader menu, or Books / Recent / New / Authors in the Library, switches category immediately — you can already see which tab you are choosing, so there is nothing to confirm.

**The button hints are tappable.** The labelled boxes along the bottom edge, and the side hints, do exactly what the physical button under each label does — including any remapping you have configured. *Holding* a hint is the same as holding that button.

**Exit buttons.** File Transfer, its hotspot, Calibre Wireless and USB Drive (while it waits for a computer) also show an **Exit** button below their status on a touch screen. It does what **Back** does.

| Gesture | What it does |
| --- | --- |
| Tap a row, cover, folder or button hint | Open it (with *Select, then activate*: select it; tap again to open it) |
| Hold a book on Home, or a row or cover in the Library | Its options menu ([on Home](home-and-library.md#options-for-a-book), [in the Library](home-and-library.md#books-tab)) |
| Hold a button hint | The same as holding that button |
| Swipe up / down over a list | Page the list (on both Bookmarks lists and Wi-Fi networks, a swipe does nothing for now) |
| Swipe **right from the left edge** | Back |
| Swipe **down from the top edge** | Reading light panel |
| **Hold the top-left corner** | Toggle the reading light — the same as in a book |

> The LilyGo T5 S3 has a **Down** key but no **Up** key, so paging a list *backward* has no physical button there — a swipe is how you do it, or, on the lists that follow [Moving Through Lists](getting-started.md#moving-through-lists), holding the **«** hint box. Swipes work on every touch board, including the **X4 Pro**, **BOOX Picco**, **Murphy M3** and **EEGO A4**, which all have both **Up** and **Down** keys.

### The Reading Page: Taps and Holds

The page is divided into three columns. The outer columns turn pages over their whole height; the middle column is split into three.

```
 +-----+---------------------+-----+
 |     |        Top          |     |
 |     +---------------------+     |
 | Prev|       Centre        | Next|
 | page|                     | page|
 |     +---------------------+     |
 |     |       Bottom        |     |
 +-----+---------------------+-----+
```

| Gesture | Default |
| --- | --- |
| Tap left column | Previous page |
| Tap right column | Next page |
| Tap centre | Reader bars |
| Tap the status bar | Reader bars |
| Tap top / bottom | *(nothing — reserved for vertical gestures)* |
| Hold a word | Look that word up in the dictionary |
| Hold a link | The same as tapping it: opens the note, or follows the link |
| Hold left / right column | Previous / Next chapter |
| Hold centre | Pick a word for the dictionary |
| Hold bottom | Bookmark this page, or remove its bookmark |
| Hold top | *(nothing)* |

A hold on a word or a link goes to the word or the link, whichever column it stands in; on a margin, a blank line or a picture it goes to the column. To give a held word another action, change **Long tap on text** under **Settings → Controls → Gesture actions**; *Zone's action* there makes a word do what its column does. With no dictionary chosen, a word does that anyway.

**Touch Page Turn** decides what the two outer columns do (in a book whose pages turn right to left, the outer columns swap: the left one shows the next page and the right one the previous):

| Mode | What the page does |
| --- | --- |
| **Tap Zones** *(default)* | Tap the left third for the previous page, the right third for the next |
| **Tap Zones (Inverted)** | The same, mirrored |
| **Swipe** | Horizontal swipes turn pages; the taps stay free |
| **Tap Zones + Swipe** | Both: the outer-third taps and horizontal swipes turn pages, one page per touch |
| **Off** | The page ignores touch for page turns |

A tap on the status bar, at the top or the bottom of the page wherever it is shown, opens the reader bars even in the two outer columns: the band from the screen edge to the text (at least about a fingertip tall) belongs to the status bar, and the columns turn pages everywhere else.

| Tap / hold zones (`Gesture overview`, 1 / 3) | Reading page (tap the status bar) | Reader bars opened (with light icon) |
| --- | --- | --- |
| <img src="../images/touch/gesture-overview-taps.png" width="200" height="333" alt="Gesture overview page 1 of 3 on a BOOX Picco: Tap / hold zones showing the three columns, middle top/centre/bottom cells and four corner squares with bold tap labels and hold labels underneath."> | <img src="../images/touch/status-bar-page.png" width="200" height="333" alt="A reading page of Moby-Dick on a BOOX Picco with the status bar along the bottom edge showing battery, chapter title, page count and percentage."> | <img src="../images/touch/status-bar-bars.png" width="200" height="333" alt="The reader bars opened over Moby-Dick on a BOOX Picco after tapping the status bar: top bar with back arrow, book title, reading light sun icon and bookmark star; bottom bar with the five tab icons."> |

The centre tap for the reader bars has no switch of its own. To turn it off, bind **Tap centre** to *Ignore (do nothing)* in *Gesture actions* — the bottom-edge swipe and the Confirm button still reach the bars.

### The Reading Page: Swipes

**A vertical swipe is decided by where your finger starts, not where it ends.** Put your finger on the control you want, then move; you never have to judge distance. A swipe needs about 60 px of travel to count as a swipe rather than a tap.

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
| Swipe left / right elsewhere | Next / Previous page *(in the Swipe and Tap Zones + Swipe modes)* |

In a book whose pages turn right to left, the page swipes mirror (a swipe towards the right shows the next page) and, with **Page Turn Buttons** on "Follow Book", so do the two ten-page swipes: the swipe inside the left column skips 10 pages forward. The other gestures, including the holds that skip a chapter, are not mirrored.

The left and right edge columns stop short of the top and bottom bands, so a swipe starting in a corner cannot mean two things at once. A vertical swipe down the **middle** of the page does nothing on purpose — it stops a thumb resting mid-page from dimming the screen.

The ten-page skips read as one rule with the taps beside them: the left column already means *back*, so a tap there goes back one page and a sideways flick in either direction inside that column goes back ten (matching **Swipe sideways, left zone** and **Swipe sideways, right zone**). Every gesture above is the default and can be amended individually under **Settings → Controls → Gesture actions**.

<img src="../images/touch/swipe-zones.svg" width="380" height="417" alt="Reading page swipe zones: swipe down from top edge (14%) for the reading light panel, up from bottom edge (14%) for the reader bars; in the left third, swipe up/down in the outer 25% edge for brightness and sideways to skip 10 pages back; in the right third, swipe up/down in the outer 25% edge for warmth and sideways to skip 10 pages forward; in the centre third, swipe sideways to turn pages in Swipe modes while vertical swipes do nothing.">

### Corners, and Two Fingers

**The four corners answer only to a hold, never a tap**, so adding them changed the meaning of no tap anywhere. Each corner is one eighth of the screen's *shorter* side, which keeps it square and the same physical size whichever way you hold the device.

| Gesture | Default |
| --- | --- |
| **Hold the top-left corner** | **Toggle the reading light** |
| Hold the other three corners | *(nothing — free for you to assign)* |

The top-left corner hold works on **every screen**, not just while reading. One gesture, one meaning, wherever you are — a reader should not have to know which screen they are on to turn the light off.

> The reading light is the one control the brightness swipes cannot reach: swiping down only dims to a minimum, and swiping up on a dark screen turns the light *on*. Turning it **off** needs its own gesture, and a corner hold is deliberate enough not to fire while you shift your grip.

**Double-press the Power button** for the same thing without touching the screen at all (the default on the X4 Pro, LilyGo T5 S3 and EEGO A4). Sleeping requires **holding** Power: by default, a single short press is ignored on the X4 Pro, LilyGo T5 S3 and EEGO A4, and acts as Confirm on the BOOX Picco (where double-press Power is Back and the slide switch toggles the light). On the Murphy M3 there is no separate Power key and holding Confirm sleeps by default. All Power and Confirm actions are defaults and can be amended individually under **Settings → Controls → Button Actions**. This is the route to reach for in the dark: no overlay can cover a physical button.

Two-finger gestures work on the devices whose touch controller reports more than one finger: the X4 Pro, the T5 S3, the BOOX Picco and the EEGO A4.

| Gesture | Default |
| --- | --- |
| Pinch in / out | Smaller / Larger text |
| Rotate clockwise / anticlockwise | Change orientation forward / back |

Turning two fingers back the way they came undoes the rotation rather than advancing three more steps.

<img src="../images/touch/gesture-overview-two-fingers.png" width="220" height="366" alt="Gesture overview page 3 of 3 on a BOOX Picco: Two fingers showing Pinch in (Smaller Text), Pinch out (Larger Text), Rotate clockwise (Change Orientation) and Rotate counterclockwise (Change Orientation Back).">

### Per-Device Differences

| | X4 Pro | LilyGo T5 S3 | Murphy M3 | BOOX Picco | EEGO A4 |
| --- | --- | --- | --- | --- | --- |
| Physical keys | Up, Down, Power | Down, Power | Confirm, Up, Down | Up, Down, Power, slide switch | Up, Down, Power |
| Back / Confirm | Home key: hold / tap | Home key: hold / tap | Confirm key: press twice / press | Power: press twice / press | Home key: hold / tap |
| Top edge, swipe down | Reading light | Reading light | Reading light | Reading light | Reading light, on units that have one |
| Bottom edge, swipe up | Reader bars | Reader bars | Reader bars | Reader bars | Reader bars |
| Right edge, swipe up/down | Light warmer / cooler | *(free — single-channel light)* | *(free — single-channel light)* | Light warmer / cooler | Light warmer / cooler |
| Two-finger gestures | Yes | Yes | No | Yes | Yes |

On a touch device **without** a reading light the two vertical edges swap roles: the top edge becomes the reader bars, there being no light panel to put there, and the bottom edge returns Home.

### Turning Touch Off

- **Settings → Controls → Touch Lock** → *On* turns touch off everywhere, the reading page included: page turns, the reader bars and gestures. Only the light panel still answers: **swipe down from the top edge** on any screen, and everything in it works as usual. Its crossed-out hand, black while the lock is on, switches the lock on and off. Read and navigate by the keys alone, with a hand resting on the glass. The keys keep working, the Home key of the X4 Pro, the LilyGo T5 S3 and the EEGO A4 among them, and touching the glass does not keep the device awake. Bind **Toggle Touch Lock** to a key to switch it with one press (not to a gesture: no gesture reaches the device while it is on), or on the BOOX Picco set the slide switch to "Touch".
- **Settings → Controls → Touch Page Turn** → *Off* stops touch turning pages, and nothing else.
- **Settings → Controls → Touch Navigation** → *Off* silences touch outside the reading page, the reader menu, table of contents and dictionary included. The light panel pulled down over the page is part of it and keeps touch.
- **Settings → Controls → Tap Action** switches list rows between select-then-open and open-on-first-tap.
- Any single gesture can be set to **Ignore (do nothing)** in *Gesture actions* to switch just that one off. This is different from **Built-in**, which means "leave this to the screen" — each row names what Built-in will actually do, so "Swipe left" reads *Next Page* while you are in Swipe mode and *Nothing* when you are not.
- The action **Toggle Touch Navigation** can be bound to a button, if you want to silence touch outside books without going into Settings.

### If a Gesture Does Nothing

1. Open **Settings → Controls → Gesture overview** and check what that zone is actually assigned to. A gesture showing *Built-in* does whatever the reader would have done anyway, which for most zones is nothing.
2. A vertical swipe must **start** in the edge column or band it belongs to. Starting mid-page is unassigned by design.
3. A swipe needs about 60 px of travel to register as a swipe rather than a tap.
4. Light and warmth actions do not appear on a device without that hardware, and two-finger actions do not appear on a controller that reports a single finger. The overview page only ever shows what your device can do.
5. Corner zones answer to a **hold**, not a tap.

For the developer-facing account of how this was built and why each default was chosen, see [`docs/touch-gestures.md`](../touch-gestures.md) and [`docs/contributing/touch-architecture.md`](../contributing/touch-architecture.md).

---

## Reading Light

*Devices with a frontlight or backlight only.*

Under **Settings → Display → Reading light**:

- **Reading Light** — on / off
- **Brightness** — 1–100%. The scale is perceptual, so the low end has as many usable steps as the top; there is deliberately no 0%, because that is what the on/off switch is for
- **Warmth** — 0 (fully cool) to 100 (fully warm). Only on a device with a second warm channel. Brightness is the *total* light and warmth splits it between the two LED strings, so changing it shifts the colour without changing how bright the page looks
- **Restore Light on Wake** — whether waking brings the light back. Brightness and warmth are always remembered; this only controls the on/off state

Both sliders **preview as you move them**, so you can judge the level by looking at the page rather than at a number. Cancel puts back what you had. If the light was off when you opened the slider, previewing lights it and both Cancel *and* Confirm put it back off — asking for a brightness is not asking for the light to come on.

The quickest routes to it without opening Settings:

- **Swipe down from the top edge** for the light panel, on any screen, and **swipe up** or tap below it to close it. Its **Dark Mode** switch turns Dark Mode on or off in one tap; the panel closes and the screen comes back in the other colours. Under **Scheduled** it holds until the dark hours next start or end. The row below the levels acts on the screen under the panel, which closes for it: **sleep**, **turn the page** to the next orientation (in an EPUB, TXT or Markdown book), **[Touch Lock](#turning-touch-off)**, and a **full refresh** that clears ghosting. Over such a book the BOOX Picco also has **[Auto-Rotate](settings.md)** there, a tilted page between two arrows: black while it is on, and a tap switches it without closing the panel. The page then turns once the panel is closed
- **Hold the top-left corner**, or **double-press Power** (on the BOOX Picco: the slide switch), to toggle it
- **Swipe up / down at the left edge** to brighten and dim, and at the right edge for warmth

<img src="../images/touch/light-panel.png" width="240" height="399" alt="The Reading light drawer pulled down from the top edge over Moby-Dick on a BOOX Picco: Brightness bar at 66% with minus and plus at its ends and a light bulb that switches the light; Warmth bar at 80% with minus, plus and a half-filled disc for Dark Mode; below them buttons for sleep, page rotation, Auto-Rotate (black, being on), Touch Lock and a full refresh; drag handle above the book page.">

Adjusting brightness while the light is off turns it on — a brightness gesture always means "I want light". These all work on the home screen and in menus as well as in the reader, so you can find a book in the dark.

The same actions are bindable to any button or gesture: **Toggle Reading Light**, **Light Brighter**, **Light Dimmer**, **Open Light Panel**, and on a warm/cool device **Light Warmer** and **Light Cooler**. The light panel also works from the keys, with touch off or locked: **Back** closes it, **Confirm** switches the light, and **Up** / **Down** brighten and dim it in 5% steps (hold to keep going). The LilyGo T5 S3 has no Up key, so there the keys only dim it. Warmth is set by touch.

---

[← Previous: Reading Books](reading.md) · [User Guide](../../USER_GUIDE.md) · [Next: File Transfer, OPDS & KOReader Sync →](transfer-and-sync.md)
