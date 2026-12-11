# Witch Reader User Guide

Welcome to **Witch Reader** firmware. This guide outlines the hardware controls, navigation, and reading features of the device.

- [Witch Reader User Guide](#witch-reader-user-guide)
  - [Quick Start](#quick-start)
    - [Xteink X3 and X4](#xteink-x3-and-x4)
    - [Xteink X4 Pro](#xteink-x4-pro)
    - [Xteink X4 Classic](#xteink-x4-classic)
    - [LilyGo T5 S3 Pro](#lilygo-t5-s3-pro)
    - [Murphy M3](#murphy-m3)
    - [BOOX Picco](#boox-picco)
    - [EEGO Reader A4](#eego-reader-a4)
    - [Experimental boards](#experimental-boards)
    - [On a touch screen](#on-a-touch-screen)
  - [1. Hardware Overview](#1-hardware-overview)
    - [Button Layout](#button-layout)
    - [Moving through lists](#moving-through-lists)
  - [2. Power \& Startup](#2-power--startup)
    - [Power On / Off](#power-on--off)
    - [First Launch](#first-launch)
  - [3. Screens](#3-screens)
    - [3.1 Home Screen](#31-home-screen)
    - [3.2 Reading Mode](#32-reading-mode)
    - [3.3 Library Screen](#33-library-screen)
    - [3.4 Recent, New and Authors](#34-recent-new-and-authors)
    - [3.5 Book Info Screen](#35-book-info-screen)
    - [3.6 File Transfer Screen](#36-file-transfer-screen)
      - [3.6.1 Calibre Wireless Transfers](#361-calibre-wireless-transfers)
      - [3.6.2 USB Transfer (over the cable)](#362-usb-transfer-over-the-cable)
      - [3.6.3 USB Drive](#363-usb-drive)
      - [3.6.4 OPDS Catalogs](#364-opds-catalogs)
      - [3.6.5 Leaving a Wi-Fi screen](#365-leaving-a-wi-fi-screen)
    - [3.7 Settings](#37-settings)
      - [3.7.1 Display](#371-display)
      - [3.7.2 Reader](#372-reader)
      - [3.7.3 Controls](#373-controls)
      - [3.7.4 System](#374-system)
      - [3.7.5 OPDS Servers (Multiple Libraries)](#375-opds-servers-multiple-libraries)
      - [3.7.6 Web Settings (WiFi + OPDS)](#376-web-settings-wifi--opds)
      - [3.7.7 KOReader Sync Quick Setup](#377-koreader-sync-quick-setup)
    - [3.8 Sleep Screen](#38-sleep-screen)
    - [3.9 Weather Screen](#39-weather-screen)
  - [4. Reading Mode](#4-reading-mode)
    - [Page Turning](#page-turning)
    - [Chapters cut after their heading](#chapters-cut-after-their-heading)
    - [Chapter Navigation](#chapter-navigation)
    - [System Navigation](#system-navigation)
    - [Bookmarks](#bookmarks)
    - [Searching the book](#searching-the-book)
    - [Finished Book Screen](#finished-book-screen)
    - [Protected books](#protected-books)
    - [Text Shaping, RTL, CJK & Vertical Formatting](#text-shaping-rtl-cjk--vertical-formatting)
      - [How Witch Reader compares with CrossPoint, CrossInk and Matcha Reader](#how-witch-reader-compares-with-crosspoint-crossink-and-matcha-reader)
    - [Supported Languages](#supported-languages)
    - [Language packs](#language-packs)
      - [Interface languages](#interface-languages)
      - [Hyphenation packs](#hyphenation-packs)
      - [Interface packs](#interface-packs)
  - [5. Touch Controls](#5-touch-controls)
    - [5.1 The two master switches](#51-the-two-master-switches)
    - [5.2 Menus, lists and everything outside a book](#52-menus-lists-and-everything-outside-a-book)
    - [5.3 The reading page: taps and holds](#53-the-reading-page-taps-and-holds)
    - [5.4 The reading page: swipes](#54-the-reading-page-swipes)
    - [5.5 Corners, and two fingers](#55-corners-and-two-fingers)
    - [5.6 Reading light](#56-reading-light)
    - [5.7 Per-device differences](#57-per-device-differences)
    - [5.8 Turning it off](#58-turning-it-off)
    - [5.9 If a gesture does nothing](#59-if-a-gesture-does-nothing)
  - [6. Chapter Selection Screen](#6-chapter-selection-screen)
  - [7. Current Limitations \& Roadmap](#7-current-limitations--roadmap)
  - [8. Troubleshooting Issues \& Escaping Bootloop](#8-troubleshooting-issues--escaping-bootloop)


## Quick Start

New to the reader? These are the steps to your first book, and what the keys do on your device.

1. **Add books.** Copy them to the SD card, in any folder. Later you can also send them over Wi-Fi
   or USB with **[File Transfer](#36-file-transfer-screen)**.
2. **Turn the device on** with the key listed for your device below. The **Home** screen opens.
3. **Open a book.** Choose **Library**, move to a book, and open it.
4. **Read.** Turn the pages. Press **Confirm** (or tap the middle of the page or the status bar) for the
   reader bars: the table of contents and bookmarks, where you are in the book, the layout, the
   orientation, and **More** for the reader menu with every other per-book setting.
5. **Leave the book** with **Back**. Your place is saved.
6. **Put the device to sleep** with the same key that turned it on. If you forget, it sleeps by
   itself after 10 minutes.

The labels along the bottom of the screen always show what each button does at that moment. To
change what a button does, see **[Controls](#373-controls)**.

In the tables, **hold** means about a second, and a little less for Power and the Home key.

### Xteink X3 and X4

Every button is a real key. On both, the four front buttons are two double keys: **Back** and
**Confirm**, then **Left** and **Right**. The X4 has all its side keys on the right edge. The X3 has
**Up** on the left, **Down** on the right, and **Power** and **Reset** on the top edge.

<img src="docs/images/devices/xteink-x4.svg" width="320" alt="Xteink X4. Below the screen, left to right: a double key for Back and Confirm, and a double key for Left and Right. Right edge, top to bottom: Power, a double key for Up and Down, Reset."> <img src="docs/images/devices/xteink-x3.svg" width="320" alt="Xteink X3. Below the screen, left to right: a double key for Back and Confirm, and a double key for Left and Right. Up on the left edge and Down on the right edge, near the top. Reset and Power on the top edge, with Reset to the left.">

*The X4 (left) and the X3 (right). Like the other drawings here, these show where the keys are, not the device's exact shape.*

| Key | Press | Hold |
| --- | --- | --- |
| **Power** | | Turn on, or sleep |
| **Back** | Go back, leave a book | Go to the Home screen |
| **Confirm** | Open the selected row. In a book: open the reader bars | |
| **Left** / **Right** | In a book: previous / next page. In a list: what the label says | In a book: previous / next chapter. In a list: page back / forward |
| **Up** / **Down** | In a book: previous / next page. In a list: move up / down | In a book: previous / next chapter. In a list: jump to the first / last row |
| **Reset** | Restart the device | |

### Xteink X4 Pro

**Up** is on the left edge, **Down** and the small **Power** key on the right, and a small **Reset**
key on the top edge. The touch-sensitive **Home key** below the screen does the work of Back and
Confirm, which have no keys of their own.

<img src="docs/images/devices/xteink-x4pro.svg" width="320" alt="Xteink X4 Pro. Left edge: Up. Right edge: Power near the top, with Down below it, level with Up. Top edge, at the right: Reset. Round Home key below the screen.">

| Key | Press | Hold |
| --- | --- | --- |
| **Power** | Twice quickly: reading light on or off | Turn on, or sleep |
| **Home key** | Works as **Confirm**: open the selected row. In a book: open the reader bars | Works as **Back**: go back, leave a book |
| **Up** / **Down** | In a book: previous / next page. In a list: move up / down | In a book: previous / next chapter. In a list: jump to the first / last row |
| **Reset** | Restart the device | |

To reach the Home screen, hold the **Back** box on the screen.

### Xteink X4 Classic

The X4's four keys below the screen and the X4 Pro's side keys: **Up** on the left edge, **Down** on the right, and
**Power** above it. There is no touch screen and no reading light.

<img src="docs/images/devices/xteink-x4-classic.svg" width="320" alt="Xteink X4 Classic. Below the screen, left to right: a double key for Back and Confirm, and a double key for Left and Right. Right edge: Power near the top, with Down below it, level with Up on the left edge.">

| Key | Press | Hold |
| --- | --- | --- |
| **Power** | | Turn on, or sleep |
| **Back** | Go back, leave a book | Go to the Home screen |
| **Confirm** | Open the selected row. In a book: open the reader bars | |
| **Left** / **Right** | In a book: previous / next page. In a list: what the label says | In a book: previous / next chapter. In a list: page back / forward |
| **Up** / **Down** | In a book: previous / next page. In a list: move up / down | In a book: previous / next chapter. In a list: jump to the first / last row |

### LilyGo T5 S3 Pro

The reader uses two keys on the left edge and a touch-sensitive **Home key** below the screen. There
is no Up, Back or Confirm key.

<img src="docs/images/devices/lilygo-t5s3.svg" width="320" alt="LilyGo T5 S3 Pro. Left edge: Power, marked BOOT, with Down, marked IO48, below it. Home key below the screen. Right edge, level with those two: the RST button with the PWR button below it, both marked do not press.">

| Key | Press | Hold |
| --- | --- | --- |
| **Power** (marked BOOT) | Twice quickly: reading light on or off | Turn on, or sleep |
| **Home key** | Works as **Confirm**: open the selected row. In a book: open the reader bars | Works as **Back**: go back, leave a book |
| **Down** (marked IO48) | In a book: next page. In a list: move down | In a book: next chapter. In a list: jump to the last row |

> [!WARNING]
> **Do not press the reset (RST) and power (PWR) buttons on the right edge.** They have no function
> in the reader, and pressing them can do harm. The reader cannot see the power button, and the
> reset button restarts the device at once, so neither gives it the chance to save first. To turn
> the device off, hold the **BOOT** key on the left. Use the reset button only if the device has
> frozen.

To turn back a page, tap the left side of the screen. To move up a list, tap the **Up** box at the
side of the screen, or swipe. To reach the Home screen, hold the **Back** box on the screen.

### Murphy M3

There are only three keys that the reader can use, and none of them is Power or Back. **Confirm**
does those jobs too. All three are on the right edge: **Up**, **Down**, then **Confirm**.

<img src="docs/images/devices/murphy-m3.svg" width="320" alt="Murphy M3. Right edge, top to bottom: Up, Down, Confirm. Left edge, near the bottom: the Reset button, marked do not press.">

| Key | Press | Press twice quickly | Hold |
| --- | --- | --- | --- |
| **Confirm** (the lowest key) | Open the selected row. In a book: open the reader bars | **Back**: go back, leave a book | **Sleep**. While asleep, hold it briefly to wake |
| **Up** / **Down** | In a book: previous / next page. In a list: move up / down | | In a book: previous / next chapter. In a list: jump to the first / last row |

> [!WARNING]
> **Do not press the reset button on the left edge.** It has no function in the reader, and pressing
> it can do harm. It restarts the device at once, so the reader gets no chance to save first. Use it
> only if the device has frozen.

- **Back**, **Left** and **Right** exist only as the boxes on the screen. Tap a box to press that
  button, and hold it to hold the button. To reach the Home screen, hold the **Back** box.
- Holding the Confirm box (the second one, labelled **Select** or **Open**) is the same as holding
  Confirm, so it puts the device to sleep.
- A press of Confirm takes effect after a short pause, because the device waits to see if a second
  press follows.
- A new screen takes about a second to appear. The press has registered, so there is no need to
  press again.

Double and long Confirm can be changed under **Settings → Controls → Button Actions**.

### BOOX Picco

The Picco has three keys, **Power**, **Up** and **Down**, a slide switch, and a touchscreen. There is no Back or
Confirm key: **Power** does both jobs, and the boxes at the edge of the screen do the rest. **Power** sits near the
top of the right edge, with **Up** and **Down**, a double key, further down; the microSD slot is low on the same
edge, the slide switch in the lower part of the left edge, and the USB-C port in the bottom edge.

<img src="docs/images/devices/boox-picco.svg" width="320" alt="BOOX Picco. Right edge, top to bottom: Power, a double key for Up and Down, and lower down the microSD card slot. Left edge, in its lower part: the slide switch. Bottom edge, in the middle: the USB-C port.">


| Key | Press | Press twice quickly | Hold |
| --- | --- | --- | --- |
| **Power** | Works as **Confirm**: open the selected row. In a book: open the reader bars | **Back**: go back, leave a book | Turn on, or sleep |
| **Up** / **Down** | In a book: previous / next page. In a list: move up / down | | In a book: previous / next chapter. In a list: jump to the first / last row |

The **slide switch** turns the reading light on and off. **Settings → Controls → Slide Switch** makes it switch
Dark Mode instead, or touch (off is **Touch Lock**: no touch anywhere, for reading by the keys alone), or nothing.
Wherever it is set, the switch's position counts at start-up and each time it moves; in between, the light, Dark Mode
and Touch Lock can still be changed on the screen.

A press of Power takes effect after a short pause, because the device waits to see if a second press follows.
Single and double Power can be changed under **Settings → Controls → Button Actions**.

### EEGO Reader A4

Three keys and a touch screen: **Power** on the top edge, **Up** and **Down** on the right one. The round,
touch-sensitive **Home key** below the screen does the work of Back and Confirm, which have no keys of their own.

<img src="docs/images/devices/eego-a4.svg" width="320" alt="EEGO Reader A4. Top edge, right of the middle: Power. Right edge, top to bottom: Up, near the top, and Down, a longer key. Small round Home key below the screen.">

| Key | Press | Hold |
| --- | --- | --- |
| **Power** | Twice quickly: reading light on or off, on a unit that has one | Turn on, or sleep |
| **Home key** | Works as **Confirm**: open the selected row. In a book: open the reader bars | Works as **Back**: go back, leave a book |
| **Up** / **Down** | In a book: previous / next page. In a list: move up / down | In a book: previous / next chapter. In a list: jump to the first / last row |

To reach the Home screen, hold the **Back** box on the screen.

The first three times it goes to sleep while plugged in, "Going to sleep" stays up for about ten seconds: the screen
measures the voltage it needs to hold a still picture. A sleep that keeps the page on screen does not measure.

### Experimental boards

Witch Reader is also built for the **Seeed reTerminal Sticky**, which its developers have not run it on. Its build
comes with every release, marked experimental, because people asked for it. Expect rough edges: it may not start,
sleep or wake properly, so back up the whole flash before the first install (the [README](README.md) says how) and
[tell us](https://github.com/jpirnay/witchhunt-reader/issues) what works. **Settings → System → System Information**
shows **Board support: Experimental** on it.

From the board's description, not checked on a unit: one key is both Confirm (a press) and Power (hold it to sleep),
there are **Up** and **Down**, and the touch screen does the rest. It has no USB Drive.

### On a touch screen

On the **X4 Pro**, the **LilyGo T5 S3**, the **Murphy M3**, the **BOOX Picco** and the **EEGO A4** (and the
experimental Sticky), a finger does most of what the keys do.

| Where | Touch | What it does |
| --- | --- | --- |
| In a list | Tap a row | Open it (or, with **Tap Action** on *Select, then activate*, highlight it first) |
| In a list | Swipe up / down | Move a page |
| In the Library | Hold a row or cover | Open its options |
| Anywhere | Tap a box at the edge of the screen | Press the button it names. Hold it to hold the button |
| Anywhere | Swipe down from the top edge | Open the reading light |
| Outside a book | Swipe in from the left edge | Back |
| In a book | Tap the left / right side | Previous / next page |
| In a book | Tap the middle, or the status bar | Open the reader bars |

There is much more in **[Touch Controls](#5-touch-controls)**.

---

## 1. Hardware Overview

Eight devices are supported: the **Xteink X3**, **Xteink X4** and **Xteink X4 Classic** (buttons only), and the
**Xteink X4 Pro**, **LilyGo T5 S3 Pro**, **Murphy M3**, **BOOX Picco** and **EEGO Reader A4** (buttons and a
touchscreen).

### Button Layout

On the **X3, X4 and X4 Classic**, the firmware uses the manufacturer's own button layout by default.
**[Quick Start](#quick-start)** has a drawing of each device:

| Location | X4 | X3 | X4 Classic |
| --- | --- | --- | --- |
| **Bottom Edge** | **Back**, **Confirm**, **Left**, **Right** | **Back**, **Confirm**, **Left**, **Right** | **Back**, **Confirm**, **Left**, **Right** |
| **Right Side** | **Power**, **Up**, **Down**, **Reset** | **Down** | **Power**, **Down** |
| **Left Side** | | **Up** | **Up** |
| **Top Edge** | | **Power**, **Reset** | |

The **X4 Pro**, **LilyGo T5 S3**, **Murphy M3**, **BOOX Picco** and **EEGO A4** have far fewer keys, and make up the difference
with the touchscreen:

| Device | Physical keys | Back / Confirm |
| --- | --- | --- |
| **X4 Pro** | Up, Down, Power | Capacitive Home key — **tap** for Confirm, **hold** for Back |
| **LilyGo T5 S3** | Down, Power | Capacitive Home key — **tap** for Confirm, **hold** for Back |
| **Murphy M3** | Confirm, Up, Down | **Confirm** key, and **press twice** for Back. **Hold** Confirm to sleep: there is no Power key |
| **BOOX Picco** | Up, Down, Power, slide switch | **Power** for Confirm, and **press twice** for Back |
| **EEGO A4** | Up, Down, Power | Capacitive Home key — **tap** for Confirm, **hold** for Back |

The T5 S3 has no **Up** key at all. On lists that follow **[Moving through lists](#moving-through-lists)**
the side **Up** box stands in for it, and any list pages backward with a swipe — see
**[Touch Controls](#5-touch-controls)**.

Button layout can be customized in the **[Controls Settings](#373-controls)**.

On the touch devices everything can also be driven by finger — see
**[Touch Controls](#5-touch-controls)**. Touch never replaces a button: every key keeps its
function, and all touch behaviour can be switched off.

### Moving through lists

The firmware's lists are moving to one set of buttons, a screen at a time. So far these work this
way: the **OPDS catalog** and the **OPDS servers** with their settings, **Settings** and the
**reader menu**, the option lists and pickers they open (fonts, dictionaries, language, keyboard
layouts, long option lists such as the time zone), the menus (file options, Home's More, clock,
KOReader sync, weather settings, quick overrides), **File Transfer**'s choice of mode, **Customise
Status Bar**, the **font manager**, **Reading Stats**' book list, the weather city search results,
the screen shown when you finish a book and an EPUB's **[table of contents](#6-chapter-selection-screen)**.
Other lists still behave as their own sections describe.

| Button | Press | Hold |
| --- | --- | --- |
| **Up / Down** | Move one row; tap twice quickly to jump a page | Jump to the first / last row (in Settings and the reader menu: switch to the previous / next tab) |
| **Left / Right** | Move one row, or the action the screen shows | Page back / forward; keep holding to keep paging |
| **Confirm** | Open the selected row | The same as a press |
| **Back** | Go back | Return to the Home screen (see below) |

A page jump moves the list by a screenful and keeps the selection on the same line of the screen.
On the last screen it goes to the last row, and on the first screen to the first row.

The hints show which is which. **«** on the Left box and **»** on the Right box mean *hold to
page*. The word after the arrow is what a short press does: **« Up** / **» Down** where Left and
Right move the selection, or the screen's own action, such as **« Search** / **» Info**. A box
showing only **«** or **»** has no action for the selected row right now. A short press does
nothing there, and holding it still pages.

Holding **Back** never throws away a change. Settings saves before going Home, and the reader
menu closes the book as its **Go Home** item does, keeping the menu's changes. Inside a book, the
lists opened over it (quick overrides, the pickers in the reader menu) and a file's options menu
treat a held Back as a press.

A button action you set yourself under **Settings → Controls** comes first: give a long Left or
Right press an action of its own and holding it no longer pages, and a short-press action on the
page-turn keys (Up/Down) runs as well as the move.

On a device with a touch screen, tap a hint box to press that button and hold the box to hold it. A held **«** or **»** box pages once rather than over and over, so swipe to move through
a long list quickly. Lists that work this way always show the side boxes **Up** and **Down**, so the
T5 S3, which has no Up key, can always move up.

### Questions

When the reader asks before doing something (removing a book, clearing the cache, installing an
update, saving a Wi-Fi password), the question has two buttons: the answer that leaves things as
they are (**Cancel** or **No**) first, and the one that goes ahead (**Update**, **Start**, **Yes**...)
second. Press the front button whose hint names your answer, or tap the answer on a touch screen.
**Back** always answers **Cancel**; on the X4 Pro, the T5 S3 and the EEGO A4, so does holding the
Home key.

A few questions have a third answer between the two, such as **Reset info** in a saved Wi-Fi
network's options (**Cancel**, **Reset info**, **Forget**), or **Reset** when you clear a book's
cache (**Cancel**, **Reset**, **Keep**). Their buttons are stacked one above the
other. **Back** answers **Cancel** and carries its hint, and the two front buttons answer the other
two.

### Taking a Screenshot
When the Power Button and Down button are pressed at the same time, it will take a screenshot and save it in the folder `screenshots/`. A screenshot taken in a book goes into a folder named after the book, and its name says where in the book it was taken: `screenshots/<title>/<title>_ch5_p42_4pct_<number>.bmp` (an EPUB's chapter, page and progress; TXT, Markdown and XTC books have no chapter part). Screenshots of every other screen are `screenshots/screenshot-<number>.bmp`. The picture is upright in the orientation you are holding the reader in, landscape included.

Alternatively, while reading a book, press **Confirm** (the default to open the reader bars; can be amended individually under **Settings → Controls → Button Actions**), then **More**, to open the reader menu and select **Take screenshot**. Or bind **Take screenshot** to a key or gesture under **Settings → Controls → Button Actions** (or **Gesture actions** on a touch screen): it works on every screen on any device, and is the way on the **Murphy M3**, which has no separate Power key (its Confirm key doubles as Power). The BOOX Picco has both a hardware Power key and a Down key, so **Power + Down** works there too.

---

## 2. Power & Startup

### Power On / Off

To turn the device on or off, **press and hold the Power button for approximately half a second** (the default behaviour).
Power's short and double press — for example, setting Short Press to **Sleep** so a brief press puts the device to sleep — as well as every other button's actions, can be amended individually under **Settings → Controls → Button Actions**.

The **Murphy M3** has no separate Power key: by default, hold **Confirm** for about a second to sleep and hold it briefly to wake (Confirm's actions can likewise be amended individually under **Settings → Controls → Button Actions**).

To reboot the device (for example after a firmware update or if it's frozen), press and release the Reset button, and then quickly press and hold the Power button for a few seconds.

While the device charges, a bolt shows beside the battery level, and the Battery row in **System Information** reads, for example, *80% (Charging)*.

### First Launch

Upon turning the device on for the first time, you will be placed on the **[Home](#31-home-screen)** screen.

> [!NOTE]
> On subsequent restarts, the firmware will automatically reopen the last book you were reading.

---

## 3. Screens

### 3.1 Home Screen

The Home screen is the main entry point to the firmware. It shows the most recently read book as a cover thumbnail and provides navigation to **[Reading Mode](#4-reading-mode)**, the **[Library](#33-library-screen)**, **Reading Stats**, the **[File Transfer](#36-file-transfer-screen)** screen, and **[Settings](#37-settings)**. Bookmarks and a weather panel appear as well once they have something to show.

What Home looks like is up to the **UI Theme** (**Settings → Display**). Here is each theme on a BOOX Picco held upright;
other boards lay Home out for their own screen.

| Lyra Tiles | Lyra Carousel | Lyra | Classic |
| --- | --- | --- | --- |
| <img src="docs/images/home/tiles-reader.png" width="180" alt="Lyra Tiles: a card at the top with the cover of Frankenstein, its title, author, series, reading history and progress bar; under it big tiles for Library, Reading Stats and File Transfer, then More and Settings."> | <img src="docs/images/home/lyra-carousel.png" width="180" alt="Lyra Carousel: the cover of Frankenstein large in the middle with the covers of the next books at its sides, the author, title and reading history under it, and a row of icons for Library, Reading Stats, File Transfer, Weather and Settings."> | <img src="docs/images/home/lyra.png" width="180" alt="Lyra: a highlighted card with the cover, title, author, series and progress of Frankenstein, and under it a list with icons: Library, Reading Stats, File Transfer, Weather, Settings."> | <img src="docs/images/home/classic.png" width="180" alt="Classic: the cover of Frankenstein with its title, author and Continue Reading over it, and under it framed buttons for Library, Reading Stats, File Transfer, Weather and Settings."> |

Under each book's cover is a line of its reading history, such as *Read 3h 18m over 5 days - last 6m ago*. It counts the days you opened the book on, not the number of times you opened it. Each theme shows as much of it as it has room for: where the full line would not fit, as on the X3's Lyra Carousel or at the Large UI font size, a short form such as *3h 18m · 5d* sits in the cover's badge instead. The day count is left out until the device's clock has been set.

**Lyra Tiles** (the theme a new reader starts with)**:** the book you read last fills a card at the top of the screen: its cover, title, author, series, reading history, and its progress as a percentage, the time left at your pace and a bar. Tap the card, or press **Confirm** while it is selected, to go on reading. On a touch screen, swipe left across the Home screen to bring the next of your recent books onto the card, or right for the previous one. Where the screen has room for it beside a full set of tiles, as on the LilyGo T5 S3 held upright, an **Also reading** row under the card shows the three books after it. Under the card are four big tiles, each with a large icon and its name: Library, Reading Stats, File Transfer and Bookmarks (Bookmarks once you have one; until then File Transfer takes its row). **More**, beside **Settings** in the row along the bottom, holds every place the tiles do not show. In Lyra Tiles the **Home screen** switches below do not apply: the tiles are part of the layout. Held sideways, the card takes the left half of the screen and the tiles the right.

**Lyra Tiles layouts:** **Settings → Display → Home screen → Layout** picks one of three ready-made layouts, or **Custom**, a layout of your own saved as `/.crosspoint/home.json` ([the file](./docs/home-layout.md)). **Reader** is the one above. **Dashboard** shows the book card, a clock beside a picture, and the week's reading beside a Library tile: the time read each day since the first day of the week (**First Day of Week** under **Clock Settings** in [System](#374-system)), the books finished and in progress, and your streak; choose it to open Reading Stats. **Gallery** puts a picture across the top, over a smaller book card and two tiles. Where a screen cannot hold every row with the book card at a readable size, rows are left out from the bottom, so the Murphy M3 shows Dashboard without the week's reading. The clock shows the time once the device knows it (on the X4, after a time sync), whether **Use Clock** is on or off: it moves every minute while you use the device, and every ten minutes once Home has been left alone for ten. Left on Home past midnight, the week's reading and the calendar move to the new day.

| Reader | Dashboard | Gallery |
| --- | --- | --- |
| <img src="docs/images/home/tiles-reader.png" width="180" alt="Lyra Tiles, Reader layout: the book card at the top, then tiles for Library, Reading Stats and File Transfer, then More and Settings."> | <img src="docs/images/home/tiles-dashboard.png" width="180" alt="Lyra Tiles, Dashboard layout: the book card, then a clock showing 22:51 and Sat 5 Dec beside a mountain photograph from the /home folder, then this week's reading time and streak beside a Library tile, then More and Settings."> | <img src="docs/images/home/tiles-gallery.png" width="180" alt="Lyra Tiles, Gallery layout: a mountain photograph across the top, under it a smaller book card, then Library and File Transfer tiles, then More and Settings."> |

**Your own layout:** the web interface's **Home Screen** page builds the **Custom** layout, with a preview of Home as this reader lays it out. The [Web Interface Guide](./docs/webserver.md#7-home-screen) walks through it; in short:

1. Start **[File Transfer](#36-file-transfer-screen)**, open the address the reader shows in a browser, and choose **Home Screen**.
2. **Start from** this reader's layout or a ready-made one, then add, remove and reorder up to six rows. Each row holds one widget across the screen or two side by side: the book card, Also reading, a shortcut to one place (Library, Recent books, Reading Stats, Bookmarks, File Transfer or Weather), the clock, the calendar, this week, the weather or a picture.
3. For a picture, take one from **/home**, **Upload a picture…** from your computer, or choose **From the web…**: a random photo, a month calendar with your country's public holidays, the Sun or the Earth now, a note, a QR code, or an address of your own. A picture that changes is fetched again each time the reader goes to sleep, so going to sleep then takes a few seconds longer. A note or a QR code is made once, when you save; what you type for one goes to the service that draws it, so never put a password in one.
4. **Save and use on the reader** saves the layout and switches Home to Lyra Tiles with Layout **Custom**. Home shows it when you leave File Transfer.

<img src="docs/images/home/tiles-custom-web.png" width="180" align="right" alt="A Custom layout: a compact book card for Frankenstein; under it a month calendar for December 2026 with the 5th circled and the holidays marked; under that a clock beside a picture of the Earth seen from space; then More and Settings.">

For example, this layout has a compact book card, then two pictures from the web: a month calendar with the United
Kingdom's public holidays (**From the web… → Month calendar**), and the Earth as a weather satellite sees it now
(**The Earth now (NOAA GOES-19)**), beside the clock. Each picture that changes gets a small plugin, which the page
installs as it saves: **Home screen picture 1**, **Home screen picture 2** and so on. You will find them on the web
interface's **Plugins** page. They fetch the picture again each time the reader goes to sleep (or, if you choose so for
the picture, after you close a book), so the calendar turns to the new day and the Earth shows the latest image. The page also fetches each picture once as it saves, so Home shows them at once.
Away from your Wi-Fi network, a sleep gives up on it after a few seconds, and the picture is fetched the next time the
reader is online. After 3 such sleeps in a row the reader tells you once, naming the network, and sleeps try less often
until the reader is online again.
<br clear="right">

**Pictures on Home:** the layouts with a picture take one from the folder **/home** on the SD card, a different one each time the device starts. JPEG and PNG pictures are cut to the picture's place and converted to black and white once, the first time Home shows them (it says **Loading** meanwhile), and kept in `/.crosspoint/home`; a BMP is drawn as it is, so make one at the size of its place. Until the folder holds a picture, the place says where to put one. On a device with a key for each direction, such as the X3 and X4, **Up** and **Down** move between the rows and **Left** and **Right** along a row; on the card, **Left** and **Right** bring the previous or next recent book. Elsewhere **Up** and **Down** step through everything in turn.

**Choosing what is on the Home screen:** **Settings → Display → Home screen** has one switch each for Library, Reading stats, Bookmarks, File transfer and Weather. Everything is on by default. Anything you switch off moves behind **More**, a row above Settings, so it is still one step away. Lyra Tiles does not use these switches: its tiles are part of its layout, and More holds the rest (see above). More only appears when something has been moved there. Settings itself cannot be switched off, because it is where you undo the choice.

**Correcting a book's title or author:** a metadata file next to a book with the same name (`Some Book.opf` beside `Some Book.epub`) takes precedence over the details inside the book. It works for every format the reader opens: EPUB, XTC, and TXT and Markdown, which have no details of their own. The **Details** button beside a book in the web interface's File Manager writes one for you, including the name the author is sorted under in the Library's **Authors** tab (**Sort author as**). When that file is added, changed or removed, over USB or from the web interface, the Library's Details and Covers views show the new details without the book having to be opened first, and so does the Home screen, for a book in its recent list.

### 3.2 Reading Mode

See [Reading Mode](#4-reading-mode) below for more information.

### 3.3 Library Screen

The Library is where your books are. A row of tabs under the header switches between four lists of them:

* **Books**: your folders and the books in them, as they are on the card.
* **Recent**: the books you opened last.
* **New**: the ten books added to the card most recently.
* **Authors**: everyone who wrote a book on the card; open one to see their books.

Hold **Up** or **Down** to go to the previous or next tab (their button hints read **Up / Tab** and **Down / Tab**), or tap a tab on a touch screen. While the Library is open each tab keeps your place in it, and the Library opens on the tab you left it on. **Back** at the top of a tab returns to the Home screen. The header names the folder you are in, or the author you opened, and otherwise reads **Library**.

#### Books tab

The Books tab is a full-featured browser for your books and the folders they are in. A folder with no book anywhere in it is not listed, so folders left behind by a sync or holding only covers do not get in the way; **All Files** still shows them, and so does the folder picker of **Move to folder**. A folder made with **New Folder** here opens straight away. It lists the books the reader can open (EPUB, XTC/XTCH, TXT and Markdown) and nothing else: a cover image or `.opf` file saved beside a book (see [sidecar files](docs/sidecar-files.md)) is not listed on its own, so a book downloaded from an OPDS catalogue shows up once. Images and every other file are in **Settings → System → Tools → All Files**.

* **Navigate List:** **Up** and **Down** move the selection one row; tap either twice quickly to jump a screenful. In a folder longer than one screen, **Left** and **Right** page back and forward a screenful at a time (their hints read **« Page** and **» / Options**). The Covers view moves differently; see [Book view](#book-view).
* **Open Selection:** Press **Confirm** to open a folder or read a selected book. If KOReader sync is set up, a long **Confirm** on an EPUB fetches your progress from the server before the book opens.
* **Options menu:** Hold **Right** (the page-forward button) to open the menu for the selected item. On a touch screen, a long touch on a row or cover opens the menu for that item. In a folder short enough to fit on one screen, a short press of Right opens it too. On a device without a Confirm key, such as the X4 Pro, **Confirm** opens the menu instead, and a tap on a row opens the item. The button hints always show which button does what.
  * The menu starts with the display options: **Sort By**, **Sort Direction**, **Show Hidden Files**, **Show File Extensions** and **Book view**.
  * For a book: **Open**, **Fetch Progress & Open** (an EPUB, when KOReader sync is set up), **Mark as read**, **Info** and **Delete Book Cache** (not for TXT and Markdown), **Remove**, **Move to folder**, **New Folder**, **Search** and **Search all folders**.
  * For a folder: **Open**, the display options, **Search**, **Search all folders**, **New Folder** and **Remove**, which deletes the folder and everything in it.

#### Book view

**Book view** in the options menu switches how books are shown:

* **Filenames** (the default) lists each book by its filename.
* **Details** shows each EPUB's title from its metadata, with the author and series underneath (for example "Thomas Mann · Werke #3"), and how far you have read on the right: a percentage, or **Finished**. An `.opf` metadata file beside the book overrides what is inside the book, as everywhere else. An XTC book shows the title and author from the XTC file. TXT and Markdown books carry no metadata of their own, so they keep their filename unless an `.opf` file beside them names them (the web interface's **Details** button writes one for any book).

* **Covers** shows the folder as a grid of covers, with the title and author under each. Each cover is shown whole, scaled to fit, never cropped. A finished book has a black band across the bottom of its cover with a tick and **Finished** (on a cover too small for the word, the tick alone), and one you are reading a bar in the same place. A folder appears as a folder the size of a cover, with the number of books in it and in all the folders below it (up to "999+"; "..." while they are being counted). The grid holds as many covers as the screen has room for: two rows of two on the X3 and X4, three of three on the LilyGo T5S3. **Up**/**Down** move a row and **Left**/**Right** one cover, wrapping round at the ends, and the page follows the selection. On a touch screen a tap selects a cover, a second tap opens it, and a swipe turns the page. Hold **Right** for the options menu: its hint reads **Right / Options**.
  * A book whose cover has not been made yet shows a card with its title at first. The covers of the page on screen are then made one at a time, and each appears as soon as it is ready. Pressing a button pauses this, so the screen stays responsive. A large cover can take several seconds. A cover is made once and kept, and the other tabs and the "book finished" screen use the same ones. A book with no cover at all keeps its title card; if making a cover fails, it is tried again the next time you open the folder.

The first time a folder shows a book whose details have not been read yet, its row or card shows the filename for a moment while the book is read: every EPUB and XTC, and a TXT or Markdown book with an `.opf` file beside it. After a firmware update that changes what is kept, this happens once more for each book. The screen then redraws once with the details, and after that they come up at once. Sorting and **Search** still go by filename, and **Search all folders** lists its results by filename in every view.

| Filenames | Details | Covers |
| --- | --- | --- |
| <img src="docs/images/library/view-filenames.png" width="220" alt="Library Books tab in Filenames view on an Xteink X3: tabs for Books, Recent, New and Authors above a folder [Illustrated] and three EPUB filenames."> | <img src="docs/images/library/view-details.png" width="220" alt="Library Books tab in Details view on an Xteink X3: the same folder showing each book's title with its author underneath, Pride and Prejudice by Jane Austen selected."> | <img src="docs/images/library/view-covers.png" width="220" alt="Library Books tab in Covers view on an Xteink X3: a 2 by 2 grid with a folder card for Illustrated showing 1 book, and covers for Pride and Prejudice, The Odyssey and Anne of Green Gables."> |

#### Sorting

Files and folders can be sorted by **name**, **date**, **size**, or **type**, in either ascending or descending order. The sort order is set from the options menu.

#### Organising files

* **New Folder** makes a folder inside the one you are browsing. A name the SD card cannot hold is corrected rather than refused.
* **Move to folder** opens a folder picker that shows folders only. Browse to where the file should go: the move puts it in the folder you are *browsing*, which the header names in full, not in the row under the highlight. Press **Right** (the page-forward button; labelled **Move**) to move it there, or **Left** (the page-back button; labelled **New**) to make a new folder first. **Back** cancels.
* A move is instant whatever the size of the file, because nothing is copied. It never overwrites anything: if a file of the same name is already there, or the file is already in that folder, the move is refused and the reason shown.
* A book's cover image and `.opf` file go with it when you move or remove the book here, since this screen does not list them. In **All Files** each file is moved or removed on its own.
* **Remove** on a folder deletes it and everything in it. It sits last in the menu because it cannot be undone.

#### Searching for books

Open the options menu on the **Books** tab (hold **Right**, or long-press a row on a touch screen) and choose **Search** or **Search all folders**, type part of the filename, and press **OK**:

* **Search** narrows the folder you are currently in to filenames that contain what you typed (case-insensitive across Latin, Greek and Cyrillic). The search text is shown in the header.
* **Search all folders** searches the current folder and every subfolder below it, listing each match with its relative path (for example `Wonderland/alice-illustrated`) so books in different folders can be told apart. Selecting a match opens it where it lives, and **Go to folder** in its options menu opens the folder that holds it with the book selected.
* **Back** ends a search; so does changing folder. **Clear search** in the folder's options menu does the same.
* The card is searched on demand rather than indexed in advance, so results always reflect what is on the card, including files copied over USB. **Show Hidden Files** applies to search as it does to browsing.
* Looking for words *inside* an open EPUB instead? See **[Searching the book](#searching-the-book)**.

| Options menu (`Search` / `Search all folders`) | `Search all folders` results |
| --- | --- |
| <img src="docs/images/library/options-search.png" width="240" alt="The Library options menu on an Xteink X3 showing File Visibility toggles and Utilities actions including Mark as read, Info, Move to folder, New Folder, Search and Search all folders."> | <img src="docs/images/library/search-all-folders.png" width="240" alt="Search all folders results in Classics on an Xteink X3 showing Wonderland/alice-illustrated with its subfolder path alongside Austen, Jane - Pride and Prejudice."> |

#### Large folders

Folders with many entries are handled via an SD-card-backed index so memory use stays bounded regardless of folder size.

### 3.4 Recent, New and Authors

The other three tabs list books from wherever they are on the card, with the same three views as the Books tab: **Covers**, **Details** and **Filenames**, chosen in the options menu under **Book view**. Each tab remembers its own choice. The keys are the Books tab's too: in Covers, **Up**/**Down** move a row and **Left**/**Right** one book, wrapping round at the ends; hold **Right** for the options menu. Selecting a book opens it at the last read position, and if KOReader sync is set up, a long **Confirm** on an EPUB fetches your progress first. Closing the book brings you back to the tab, and the row, you opened it from. Recent and New start in Covers, Authors in Details.

* **Recent** lists the last 100 books you opened, newest first. **Remove from recents** in its options menu takes a book off the list; it stays on the card.
* **New** lists the ten books added to the card most recently, newest first. A book only moved to another folder does not count as new.
* **Authors** lists the authors of the books on the card surname first, as "Pratchett, Terry", each with the number of books by them. Open an author to see their books, by series and then title, under the author's name as the books spell it; **Back** returns to the authors. A book that names no author is under **Unknown author**.

New and Authors come from an index of the books on the card, kept on the card in `/.crosspoint/library/`. It is kept from one session to the next, and brought up to date when you open either tab after the card has changed: a book added or removed on the device, through the web interface, Calibre or an OPDS catalogue, or over USB. Books copied onto the card in a computer's card reader are noticed when the Books tab shows one of them or the folder they are in; anything it misses, **Refresh library** in the options menu of New or Authors picks up. While the index is brought up to date the header shows **Indexing**, the tab keeps showing what it had, and the lists fill in as it goes. A book that has never been opened has to be read once for its author, so the first time takes a while on a large card; books not read yet are under **Not yet indexed** until then. The author is the one an `.opf` metadata file beside the book names, if there is one, and that file's sort name ("file-as", such as "Pratchett, Terry") is how the author is listed. Without one, the last word of the name comes first. Up to 2,000 books are indexed.

The reader's own files are not books: New, Authors and Recent leave them out, and the screen at the end of a book never suggests one as the next. These are everything in the card's `fonts`, `dictionaries`, `plugins`, `sleep` and `screenshots` folders at the top of the card (`.fonts`, `.dictionaries`, `.plugins` and `.sleep` too), such as a font's `OFL.txt` or a dictionary's `README.txt`, and the crash report, `/crash_report.txt`. The Books tab and **All Files** still list them, so the crash report can be opened where it is.

The options menu on these tabs has what you can do with the selected book: open it, mark it as read, show its details, delete its cache, **Remove** (Recent: **Remove from recents**), and **Go to folder**, which opens the Books tab in the folder the book is in, with the book selected. On New and Authors it also has **Refresh library**, which builds the index again and reads every author anew. Its display options are **Show File Extensions** and **Book view**: sorting, hidden files and searching are on the Books tab only.

### 3.5 Book Info Screen

The Book Info screen shows full metadata for a book: cover image, title, author, description (paged if long), and reading statistics. Open it with **Info** in the Library's options menu, or from the reader menu while reading.

<img src="docs/images/library/book-info.png" width="240" alt="The Book Info screen on an Xteink X3 for Pride and Prejudice by Jane Austen: the cover on the left beside the title, author, file size, reading progress, total time and last read date.">

### 3.6 File Transfer Screen

The File Transfer screen allows you to upload new e-books to the device. When you enter the screen, you'll be prompted with a WiFi selection dialog and then your X4 will start hosting a web server.

The [Web Interface Guide](./docs/webserver.md) walks through every page of the web interface, with screenshots: connecting, the first-visit setup, uploading and organising books, the EPUB optimizer, book details, settings, fonts, dictionaries, reading stats, plugins and diagnostics.

The web interface's pages are kept on the SD card, not in the firmware. The first time you open the device's address, and after a firmware update that changed them, a setup page installs them: on your WiFi network it downloads them by itself; in hotspot mode, choose the `web-….bin` file from the release page, or copy it to the top folder of the SD card. The [Witch Reader flasher](https://jpirnay.github.io/witchhunt-reader/) installs them over the USB cable right after it writes the firmware. The setup page can upload books on its own as well.

The **Dictionaries** page installs dictionaries for looking up words while you read. Choose the StarDict dictionary you downloaded, as an archive (`.zip`, `.tar.gz`, `.tar.bz2`) or as its files; your browser unpacks the parts the reader cannot use compressed, checks them and puts each dictionary into its own folder under `/dictionaries`. Then choose it on the device under **Settings → Reader → Dictionary**. The page also shows whether each installed dictionary is usable, and removes one. See [Dictionary](./docs/dictionary.md).

The **Diagnostics** page shows, in plain words, how the device last slept and started, and the history of its last sleeps and starts. **Download report** saves it, with the firmware version and device status, as one file to attach to a bug report.

The web server has no password, so it keeps away from what it should not touch: the files holding your saved Wi-Fi, OPDS and KOReader passwords can never be downloaded or changed, and folders whose names start with a dot, such as the reader's own `/.crosspoint`, can be opened only when **Show Hidden Files** is on. **Back** leaves the screen even while the web page is uploading a book or a font; the upload is cancelled.

> [!TIP]
> Advanced users can also manage files programmatically or via the command line using `curl`. See [Webserver Endpoints](./docs/webserver-endpoints.md) for details.

### 3.6.1 Calibre Wireless Transfers

Witch Reader supports sending books from Calibre using the CrossPoint Reader device plugin.

1. Install the plugin in Calibre:
   - Head to https://github.com/crosspoint-reader/calibre-plugins/releases to download the latest version of the crosspoint_reader plugin.
   - Download the zip file.
   - Open Calibre → Preferences → Plugins → Load plugin from file → Select the zip file.
2. On the device: File Transfer → Connect to Calibre → Join a network.
3. Make sure your computer is on the same WiFi network.
4. In Calibre, click "Send to device" to transfer books.

### 3.6.2 USB Transfer (over the cable)

If you'd rather not use WiFi, you can transfer books over the USB cable. On the device choose **File Transfer → USB Transfer**; the screen then waits for a host connection and shows per-operation status (e.g. *Receiving 'book.epub'*, *Saved …*).

This uses a serial protocol that is wire-compatible with **[MicroReader](https://github.com/CidVonHighwind/microreader)** by CidVonHighwind — a clean-room, independently written reimplementation of its protocol — so MicroReader's host tools work unchanged:

- Its **Calibre device plugin** ("Send to device" over USB), and
- Its `tools/serial_cmd.py` command-line tool (`--upload`, `--list`, …).

A **Total Commander / Double Commander file-system plugin (WFX)** that works with both Witch Reader and MicroReader is available at **[jpirnay/x4-filemanager-plugin](https://github.com/jpirnay/x4-filemanager-plugin)**. It lets you browse and manage the SD card directly from the file manager over the USB cable.

Full credit to CidVonHighwind for the original protocol and tooling. While a transfer is in progress the device pauses on-screen redraws and on-wire logging so the binary stream stays clean.

**Open this screen first, then connect.** Opening the USB port from a computer briefly resets the device (a hardware quirk of the ESP32-C3's USB port). As long as you've opened the **USB Transfer** screen first, the device automatically returns to this screen after that reset, so the transfer just works — press **Back** when you're done. (If you connect while on another screen, the device will simply reboot to Home; open USB Transfer and reconnect.)

### 3.6.3 USB Drive

On every supported device but the **X3** and **X4**, *File Transfer* offers **USB Drive** in place of USB Transfer. The reader appears on your computer as an ordinary USB stick, so you can copy books on and off — and reorganise folders, or clear caches — with your normal file manager. No plugin, no protocol, no WiFi.

Choose **File Transfer → USB Drive**, then connect the cable. The screen says *USB Drive Connected* once your computer has it mounted; give it up to half a minute the first time.

**When you're done, eject the drive on your computer** (or just unplug the cable). The reader then restarts by itself and returns to Home — that restart is deliberate, because your computer may have changed anything on the card and the reader has to re-read it. Nothing is lost: your reading position is saved before the drive starts.

While the drive is connected the reader is a disk and nothing else — buttons, sleep and the page you were reading are all suspended until you eject.

> These boards can do this because their USB-C port is wired straight to the processor's own USB hardware. The X3 and X4 cannot: their ESP32-C3 has no USB device controller for it.

### 3.6.4 OPDS Catalogs

Once at least one OPDS server is set up (see [OPDS Servers](#375-opds-servers-multiple-libraries)), **File Transfer** lists **OPDS Browser**. It connects to WiFi by itself and opens the catalog; with more than one server, you pick the server first. Books you download are saved to the **Download folder** chosen under **Settings → System → OPDS Servers** (the card's root unless you change it). How to move through a catalog is described under [Browsing a catalog](#375-opds-servers-multiple-libraries).

**Back** from the server list or the top of the catalog returns to File Transfer, with **OPDS Browser** selected; hold **Back** to go Home instead. If the browser had connected to WiFi, it lets go of it on the way, as every WiFi screen does (see [Leaving a Wi-Fi screen](#365-leaving-a-wi-fi-screen)). A catalog opened from a finished book's author search returns to Home.

**Backing out of a WiFi join** (at the scan, while it connects, or at the network list) leaves WiFi on; the reader lets go of it ([Leaving a Wi-Fi screen](#365-leaving-a-wi-fi-screen)) and comes back where you were going rather than at Home. Choose **OPDS Browser**, **USB Drive** or **USB Transfer** in File Transfer after such a join, and that choice opens. **Back** from Calibre Wireless returns to File Transfer on its row, **Check for Updates** and the Font Manager return to Settings, and **Sync Time** and **Detect Timezone** to Clock Settings.

### 3.6.5 Leaving a Wi-Fi screen

WiFi takes memory the reader needs back. On the **X3** and **X4**, leaving a screen that used WiFi (File Transfer,
Calibre Wireless, the OPDS Browser, the Font Manager, Check for Updates, KOReader sync, Weather, Sync Time and the
other WiFi settings) restarts the device quickly, and it comes back where you were going. All the
others turn WiFi off and go straight on while enough memory is
free, and restart the same way only when it is not. Either way, a language pack, theme, font size or time zone that
arrived during the session (from the web page, for example) is in use afterwards.

### 3.7 Settings

The Settings screen allows you to configure the device's behavior.

The settings are grouped into tabs. The screen opens on the tab bar: **Confirm** moves to the next
tab, **Down** enters its list, and **Back** on a row returns to the bar (on the bar it saves and
returns Home). **Hold Up / Down** to switch to the previous / next tab: it opens where you left it.
Moving within a tab follows **[Moving through lists](#moving-through-lists)**.

#### 3.7.1 Display

- **Reading light** *(devices with a frontlight or backlight only)*: On/off, brightness, warmth (two-channel devices) and whether waking restores the light. See **[Reading light](#56-reading-light)**.
- **Screen Edge Margin**: How much clearance to leave between the text and the edge of the glass — "Narrow" (default, the existing behaviour), "Medium" (+5 px) or "Large" (+10 px). Useful where the case comes close to the live pixels, as on the LilyGo T5 S3. Pages re-flow when it changes.
- **Time to Sleep**: Slider from 0 (Never) to 60 minutes; sets the inactivity period before the device sleeps.
- **Sleep Screen**: Which sleep screen to display when the device sleeps:
  - "Dark" (default) - The Witch Reader logo on a dark background
  - "Light" - The same logo on a white background
  - "Custom" - Custom images from the SD card; see [Sleep Screen](#38-sleep-screen) for more information
  - "Cover" - The cover of the currently open book
  - "None" - A blank screen
  - "Cover + Custom" - Book cover with fallback to Custom behavior
  - "Page Overlay" - A transparent PNG composited over the current reader page (book content shows through)
  - "Quick Resume" - A minimal screen that resumes reading immediately on wake
- **Sleep Screen Cover Mode**: How to display the cover image:
  - "Fit" (default) - Scale to fit, white borders
  - "Crop" - Scale and crop to fill the screen
- **Sleep Screen Cover Filter**: Filter applied to the cover image:
  - "None" (default) - Grayscale
  - "Contrast" - Black & white: grays become a pattern of black and white dots, the darkest shades solid black and the lightest solid white
  - "Inverted" - The same black & white picture, inverted
  - "Adaptive" - Stretches the picture between its own darkest and lightest points
  - "Equalize" - Spreads the tones by how much of the picture carries them; stronger than Adaptive, and the better choice for a mostly dark cover with a small bright title
- **Sleep Screen Info Overlay**: When the device sleeps from a book, a band along the bottom of the sleep image with the book's title, author and progress (chapter, page and percentage, counted as the status bar counted them when you closed the book):
  - "Off" (default), or the band's colour: "White", "Gray", "Black"
- **Sleep Image Selection**: How to cycle through images in the Custom sleep screen:
  - "Random" (default) - Pick a random image each time
  - "Sequential" - Cycle through images in order
- **Quick Resume on Timeout**: Whether an inactivity auto-sleep enters Quick Resume (leaving the current page on screen and resuming straight into it on wake) even when **Sleep Screen** is set to another mode. "OFF" (default) / "ON".
- **Hide Battery %**: Where to suppress the battery percentage in the status bar:
  - "Never" (default), "In Reader", "Always"
- **Screen refresh** (submenu): Settings for screen refresh behaviour while reading:
  - **Refresh Frequency** - Slider (0 = Never, up to 60): how many pages' worth of change the screen collects before a full refresh clears its ghosting. Menus count too, by how much of the screen they change: their full refresh comes when you open another screen or change tab, never while you move through a list
  - **Refresh After Image Pages** - Whether to do an extra refresh after pages containing images. Not after images shown in Black & White (see **Images**). It also covers menus: when you leave a screen with covers or pictures for one that does not show them in the same place (Home to Settings, for example), that change gets a full refresh, so no trace of the covers is left. Moving through Home or a list of covers stays quick. Off by default on the BOOX Picco, where that refresh takes the whole page through black, so an illustrated book would flash on every turn; the Picco clears a picture's gray on the next page without it
- **Sunlight Fading Fix**: Software fix for white X4 models that may fade in direct sunlight. "OFF" (default) / "ON".

**User interface**:
- **UI Theme**: Visual theme for the device UI:
  - "Classic" - The original theme
  - "Lyra" - Rounded elements and menu icons
  - "Lyra Carousel" - Lyra with a full cover carousel on the Home Screen
  - "Lyra Tiles" (default) - Lyra with a large card for the book you are reading and big labelled tiles for the screens you open most
- **UI Font Size**: Text size for menus, headers and lists: "Normal" (default) / "Large". The reader's own status bar is not affected.

  On the X3 and X4 a new **UI Theme** or **UI Font Size** shows when you leave Settings; on every other device at
  once, in Settings.
- **Dark Mode**: White text on black, in the reader and every menu. Pictures, covers and QR codes keep their own colours; sleep screens and the image viewer show as usual. Text anti-aliasing and the gray shades of pictures are off while it is on (except anti-aliased text in the EPUB reader on the LilyGo T5 S3), and the screen clears its ghosting twice as often as **Refresh Frequency** says. "OFF" (default) / "ON". On a device with a reading light the choices are "Off" / "On" / "Scheduled": **Dark From** and **Dark Until** (in half-hour steps, shown under Scheduled) set the hours, which may run past midnight. The switch happens with the next page turn or screen change after the hour, never in the middle of one, and the device does not wake for it. On the BOOX Picco the slide switch can turn Dark Mode on and off instead of the light (**Slide Switch** under **[Controls](#373-controls)**). On any device a key or gesture bound to **Toggle Dark Mode** does it from any screen; under Scheduled that holds until the dark hours next start or end.

  <img src="docs/images/reader/dark-mode.png" width="220" alt="A page of Pride and Prejudice in Dark Mode on an Xteink X3: white serif text and white status bar on a black background.">
- **Home screen** (submenu): **Layout** picks Lyra Tiles' Home: "Reader" (default), "Dashboard", "Gallery" or "Custom". The other themes use the switches below it: which entries sit on the Home screen; the rest move behind **More**. The switches are hidden while the theme is Lyra Tiles, which does not use them. See **[Home Screen](#31-home-screen)**.
- **Show Busy Indicator**: Shows a small hourglass in the middle of the screen when a button press starts a screen change that takes a second or more, such as opening or leaving a book, so you can tell the press was received. It only appears on devices whose screen refreshes fast enough for it to help, so never on the LilyGo T5 S3. "ON" (default) / "OFF".

#### 3.7.2 Reader

- **Reading Orientation**: Screen orientation for reading:
  - "Portrait" (default), "Landscape CW", "Inverted", "Landscape CCW"
- **Auto-Rotate** *(X3, X4 Classic and BOOX Picco)*: The reader turns to the way you hold the device. Turn it a quarter round, or upside down, and hold it there for a moment: the page follows. Lying flat or held near a diagonal, it keeps its orientation, and the quick flick of **Tilt Page Turn** does not turn it. An orientation you choose by hand stays until you hold the device a new way. Turning between upright and sideways lays the chapter out again; a layout the book has had before comes back at once. EPUB, TXT and Markdown books turn; XTC books are made for one orientation and do not. Also on the reader bars' **Orientation** tab. "OFF" (default) / "ON"

**Reader Font** (submenu):
- **Font Family**: Font used for EPUB reading. Includes built-in fonts (Serif, made from Adobe's Source Serif 4, and Noto Sans) plus any TrueType (`.ttf`) or OpenType (`.otf`) fonts and `.cpfont` fonts installed on the SD card. To add a TrueType or OpenType font of your own, use **Upload a font** in the web interface's Font Manager (see the [Web Interface Guide](./docs/webserver.md#8-font-manager)): the reader draws it at every size. A TrueType or OpenType font without a bold file draws bold text emboldened, and without an italic file draws italic text slanted.
- **Font Size**: For Serif and Noto Sans, 10pt to 26pt: 10pt to 18pt are typefaces designed at that size; 20, 22, 24 and 26pt are the 18pt face enlarged. For a font on the SD card, the sizes its files were built at (the number in each file name: `MyFont_8.cpfont` is 8pt), then the standard sizes above its largest file, drawn from that file enlarged. A size the selected font does not offer, such as 8pt after switching from an SD font to Serif, is shown and drawn as the nearest size it does offer, and comes back when you switch back.
- **Normalize Font Size**: Shows text the book sets only slightly larger or smaller than its body text (within 10%) at your font size. It also treats the size of the book's running text as your font size, so a book that shrinks or enlarges all its text reads at your size, with headings and small print in proportion. That size is measured from the first chapter laid out with enough text; a book whose size differs is laid out once more at that moment, keeping your place. It needs **Embedded Style** on. "ON" (default) / "OFF"
- **Text Anti-Aliasing**: Smooth grey edges on text. "Fast" (default) / "Two-Pass" / "OFF" on the X3, an X4 with an SSD1677 panel, an X4 Pro or X4 Classic with a UC8179 panel, the Murphy M3, the BOOX Picco and the EEGO A4; "ON" (default) / "OFF" on the other boards, whose screens draw both alike. The reader menu's settings and the quick overrides set it for one book.
  - **Fast** draws a text page and its grey edges in one refresh, so there is no second flicker when the grey arrives, and the edges stay on while you flip through pages quickly. The edges use one grey level instead of two. A page with images takes the two steps, unless **Images** is "Black & White".
  - **Two-Pass** shows the page first and adds its grey edges, in two grey levels, with a second refresh just after. The edges are skipped while you flip through pages quickly.
  - TXT and Markdown books take the two steps either way. Fast and Two-Pass replace the former **One-Pass Anti-Aliasing** switch: an update turns anti-aliasing that was on into Fast, whatever One-Pass Anti-Aliasing said, and a book set to "ON" in the reader menu into Fast too. Choose Two-Pass to keep the two steps.
- **Text Darkness**: Ink density for rendered text: "Normal", "Dark" (default), "Extra Dark", "Maximum", "Lighter".

**TXT/Markdown Font** (submenu):
- **Font Family**: Font used when reading `.txt` and `.md` files (independent of the EPUB font).
- **Font Size**: As for EPUB: the sizes the selected font offers.

- **Font Manager**: downloads font families over Wi-Fi and deletes the ones you no longer use. Each row shows the family, what it is for, and, until it is installed, its download size. **Download All** installs every missing family but the eight CJK ones (Japanese, Simplified Chinese, Traditional Chinese and Korean, each sans serif and serif, 1.6–7.0 MB), the twenty Indic ones (Noto Sans and Noto Serif for each of the ten scripts below), the two Arabic ones (NotoNaskhArabic and NotoSansArabic), the two Hebrew ones (NotoSansHebrew and NotoSerifHebrew) and the two Myanmar ones (NotoSansMyanmar and NotoSerifMyanmar), 34 families in all: install your language's from its own row. Download All leaves out the **[language packs](#language-packs)** too: the interface packs (ChineseUI, ChineseTradUI, JapaneseUI, KoreanUI), which draw book titles in those scripts outside a book, the **Language-** rows after the fonts, one per interface language (10–15 KB), and the **Hyphenation-** rows at the end of the list, one per language (0.2–206 KB): install your interface language's and the ones for your books from their rows. Deleting a hyphenation pack stops hyphenating that language's books. A CJK family is one file (Regular only) and an Indic, Arabic, Hebrew or Myanmar family a Regular and a Bold file, each drawn at every size. Leaving the Font Manager ends its WiFi as described under [Leaving a Wi-Fi screen](#365-leaving-a-wi-fi-screen).

- **Publisher Fonts**: what of a book's own fonts the reader uses. Needs **Embedded Style** on; a book you give a font of its own in the reader menu's Font Family keeps it. The fonts are copied out of the book on its first open (the "Indexing" popup); fonts that are WOFF or WOFF2, font collections, or encrypted, are not used. A book font without a bold face draws bold text emboldened, and without an italic face draws italic text slanted. The reader menu's settings and the quick overrides set it for one book: Off keeps that book in your font, and the other choices give it its own fonts while the setting here is Off. A book whose fonts have not been copied out yet is opened again to copy them, on the page you were reading. With a `.cpfont` family as your reader font, a book drawn in its own body font and the next book drawn in your font take turns in the same font cache: each such switch rewrites it, so the book opens a few seconds later (on the X3 about 7 s for one font size, 13 s for a whole family).
  - **Off** (default): your font for everything.
  - **Body Text**: a book that embeds its body font as TrueType or OpenType is read in that font instead of yours.
  - **Accents**: your font for the body text, and the book's other fonts where it uses them: a heading, a dedication or a quotation set in a font of its own is drawn in it, and so is a word or phrase inside a paragraph (an emphasised name, a bit of inline code). The book's three most-used such fonts are drawn, beside a built-in font of yours (Serif, Noto Sans) or a TrueType or OpenType one from the card; beside a `.cpfont` font of yours, and for the book's other fonts, text in them takes the kind of font the book names after it: Noto Sans for sans-serif, Serif for serif. Text in plain `serif` or `sans-serif` gets that built-in font too, unless the body text is in that kind already; `monospace` stays your font.
  - **All Text**: Body Text and Accents together: the book's body font for the body text, and its most-used other fonts where the book uses them.

  The TrueType and OpenType fonts the reader draws at once (yours or the book's body font, and the book's other fonts) are installed together, so moving between two books in fonts of their own, or between such a book and one without, installs them again (a few seconds; a font that stays first, such as yours, is not copied again). Together they must fit the font area; when they do not, the book's least-used other fonts are left out, one at a time.

**Layout Settings**:
- **Paragraph Alignment**: "Justified" (default), "Left", "Center", "Right", "Book Style". Sets how running text is laid out: what the book centres, or sets to the far side of the page, stays where it put it.
- **Vertical Text**: Whether a Chinese, Japanese or Korean book is set in vertical columns, read from top to bottom with the columns running from right to left. "Automatic" (default) sets a book vertically when it asks for it: its style declares vertical writing, or it declares no writing mode and turns its pages right to left. A book that declares left-to-right columns (`vertical-lr`) stays horizontal. "ON" sets every Chinese, Japanese or Korean book vertically and "OFF" none. Books in other languages are always set horizontally. The reader menu's settings and the quick overrides set it for one book. A vertical book turns its pages right to left (see **[Reading Mode](#4-reading-mode)**). A short run the book marks to be set across the column (CSS `text-combine-upright`, such as a two-digit chapter number) stands upright as one block in the space of one character. Limits for now: punctuation does not use the font's vertical forms (、 。 and small kana are moved to their place in the cell, but a wave dash 〜 is turned rather than mirrored); other Latin letters and digits run sideways (a book's `text-orientation` is not read), and so does a marked run too long to combine (more than four characters, more digits than the book allows, or wider than two characters); drop caps are not used in vertical text.

**Spacing** (submenu):
- **Top & Bottom Margin** and **Left & Right Margin**: The space above and below the text, and beside it, in Reading Mode (EPUB, TXT and Markdown): 5–40 px each, in 5 px steps, 5 by default. The top and bottom margins are never smaller than the status bar on their side. They replace the single Screen Margin, which applied to all four sides: an update gives both its value, so your pages stay as they were.
- **Line Spacing**: "80%", "85%", "90%", "95%", "100%" (default), "110%", "120%", "130%", "145%", "160%", "175%", "Book's Style". Each step is a percentage of normal spacing (100%): for most books a factor on the font's own line spacing (the built-in Noto Sans, whose own spacing is taller, takes slightly lower factors). For a Chinese, Japanese or Korean book the steps are a fixed distance between lines, whatever the font: 1.2, 1.3, 1.4, 1.5, 1.7, 1.85, 2, 2.2, 2.45, 2.7 and 3 times the text size; the CJK layout guides recommend 1.5 to 2. "Book's Style" uses the book's own line spacing where it sets one, never tighter than 95%, and 100% elsewhere. 95% to 130% are the former "Tight", "Normal", "Wide", "Extra Wide" and "Widest": an update keeps your choice, and your pages. The reader menu's settings and the quick overrides set it for one book.
- **Extra Paragraph Spacing**: "ON" (default) adds vertical space between paragraphs, not between the lines of one (a line break in a poem or an address); "OFF" indents the first line of each paragraph instead (with **Paragraph Indent** on "Book's Style", where the book sets no indent of its own).
- **Paragraph Indent**: The first-line indent of running text: "None", "0.5 em", "1 em", "1.5 em", "2 em", "Book's Style" (default). An em is the size of the text. "Book's Style" keeps the book's indent, and indents by one em where the book sets none while **Extra Paragraph Spacing** is off. The other choices replace the book's indent, a zero one included, on justified paragraphs and those aligned to the start of the line, with **Extra Paragraph Spacing** on or off; "None" removes it. Only a paragraph's first line is indented, not the line after a line break; in right-to-left text the indent is on the right. Headings, table cells, centred text and text aligned to the end of the line, a paragraph beside a picture or a drop cap, and hanging indents (a first line that starts left of the others) keep the book's. A list item keeps an indent the book sets; the one em "Book's Style" puts before its marker goes under every other choice, so the marker starts at the list's edge. Preformatted text (a code block, a poem set line by line) is never indented under any choice, "Book's Style" included, unless the book sets the indent itself. Chinese and Japanese text stays on its grid of whole characters: "0.5 em" to "1.5 em" indent by one character, "2 em" by two. TXT and Markdown files have no paragraph indent, and this setting does not change them.

**Images** (submenu):
- **Images**: "Display" (default), "Placeholder" (show a box where the image would be), "Suppress" (skip images entirely), "Black & White". Black & White lays images out as Display does and draws them as black and white dots, which the reader dithers from the image at the size it is drawn. They get no grey step, so a page with images turns like a text page: no extra refresh after it (**Refresh After Image Pages**), and with **Text Anti-Aliasing** on Fast it goes out in one refresh. Text keeps its anti-aliasing. Switching between Display and Black & White does not lay the book out again. The reader menu's settings and the quick overrides set it for one book. On the **LilyGo T5 S3**, "Display" shows a page's JPEG and PNG pictures in shades of gray instead of black and white dots, and such a page comes up with a full refresh of the screen, so it flashes once; "Black & White" keeps the dots and no flash. Text pages are not affected. A GIF, and a picture that cannot be decoded again for the gray, keeps its dots. Each picture's gray version is kept in the book's cache on the card, made ahead of the pages that show it, so a page comes up sooner from its second showing on; **Clear Reading Cache** removes these files too.
- **Placeholder for large images**: Whether to substitute an explicit placeholder for images that are too large to display inline. "ON" (default) / "OFF"

A small image inside a paragraph, at most about two lines of its text tall (an icon, an image standing in for a letter the font lacks, a small formula, an emoji), is set in its line like a word: it wraps and is justified with the text, and sits on the baseline unless the book's `vertical-align` places it otherwise (middle, text-top, text-bottom, top, bottom, or a length such as `-0.2em` that raises or lowers it). A line holding one taller than the text is taller itself. In vertical text such an image (a gaiji, a rare kanji drawn as an image) is an upright character in its column, one character wide at most and centred across it. Larger images, images the book floats or sets as a block, and an image alone in its paragraph stay on a line of their own, centred, as do the images of a ruby. A page holds at most 16 images set in lines: a line that would bring it past that starts the next page. An image inside a link to a place in the book is listed in **Footnotes** with the link (as "[link]" when the link has no text of its own) and, on a touch screen, tapping the image follows the link, unless the image covers more than half the page, which leaves the page turns to the taps. An image linked to an image file, as Project Gutenberg links each picture to its full-size file, is not listed.

- **Embedded Style**: Use the EPUB's own HTML/CSS styling. "ON" (default) / "OFF". Text the book sets to keep its spacing (program code in a `<pre>` block, or CSS `white-space: pre`, `pre-wrap` or `break-spaces`) keeps its runs of spaces, its indentation and its line breaks, a tab running to the next stop of four spaces. It is neither justified nor hyphenated, and the reader's paragraph indent leaves it alone. A line too long for the screen wraps after one of its spaces, and a word wider than the screen is cut at the edge, without a hyphen. `white-space: pre-line` keeps the line breaks only; `nowrap` wraps like any text, since a line the screen cannot hold would be lost past its edge. A `<pre>` block keeps its spacing with Embedded Style off too. Text the book asks to have in capitals, in small letters or with a capital to each word (CSS `text-transform`) is set that way. A drop cap the book sets, a large first letter it floats left or one it asks for with CSS `initial-letter` (on the paragraph's first element or its `::first-letter`, also inside `@supports (initial-letter: ...)`), stands beside the first lines of its paragraph. With `initial-letter` it spans as many lines as the book says, whatever size the book gives the letter: at most six, and fewer where it would take more than half the column. A raised or sunken cap stands above the first line or sits lower, as the book asks. There is no drop cap in right-to-left or vertical text, in a list item or a table, or in a paragraph straight after one with a drop cap. With it on, a block the book draws with a border or a background colour (a sidebar, a note, a letter, a code box) is framed on the page: its borders solid, double, dotted or dashed, in black and up to 3 px wide, and its background as a light gray shade, a dark one too, since the text stays black. A box that runs over a page break is left open at the break. Borders and backgrounds inside table cells and on words within a line are not drawn.
- **Hyphenation**: Automatic hyphenation while reading. "ON" / "OFF". Headings are never hyphenated. English is hyphenated out of the box; every other language needs its hyphenation pack from the **Font Manager**: German, French, Spanish, Italian, Portuguese, Polish, Swedish, Russian, Ukrainian, Dutch, Czech, Danish, Slovenian, Lithuanian, Catalan, Belarusian, Finnish, Turkish, Hungarian, Greek, Hindi, Marathi, Sanskrit, Bengali, Assamese, Punjabi, Gujarati, Odia, Tamil, Telugu, Kannada and Malayalam. A book in a language without its pack is laid out without hyphenation. The reader picks the pack by the book's language, as its metadata names it. In the Indic languages a line breaks between syllables, without a hyphen. On the X3 and X4 the first book in a language copies its pack into the reader's flash once ("Preparing hyphenation...", about a second for German); a pack installed from the Font Manager is copied there and then. Packs that CrossInk put in `/.crossink/hyphenation/` are used too. With **Hyphenation** on, the reader offers a missing pack itself: when you open a book whose language has a pack that is not on the card, it asks before the first page whether to download it, and so do the **Language** setting, when you pick a language whose pack is missing, and the Home screen, once after a start, for the interface language's pack (a reader updated from a firmware that had it built in). For Chinese, Japanese and Korean, which have no hyphenation, the same question offers the language's interface pack instead (ChineseUI, JapaneseUI, KoreanUI, a few MB), which draws book titles in its script outside a book. **Download** connects to Wi-Fi and installs it in the Font Manager; from a book, leaving the Font Manager brings you back to it. **No** is remembered for that language, for every book; the Font Manager still offers the pack.
- **Avoid Widows & Orphans**: End a page early rather than leave a paragraph's first line alone at its foot, or its last line alone at the top of the next page. "ON" (default) / "OFF". With a large font few lines fit on a page, and a page can end up to two lines short; turn it off to fill every page. Vertical text always fills its pages; the setting applies to horizontal pages. Headings keep with the text that follows them either way.
- **Dictionary**: Select an installed StarDict dictionary from `/dictionaries` (or **None** to disable lookups). See [Dictionary](./docs/dictionary.md).
- **Create fallback for invalid TOC**: Generate a table of contents from headings when the EPUB has an invalid or missing TOC. "ON" (default) / "OFF"
- **Reading Aids** (submenu):
  - **Bionic Reading**: Bold the first half of each word to guide the eye. "ON" / "OFF"
  - **Guide Dots**: Draw a small dot centered in the space between words to guide the eye along the line (idea borrowed from [CrossInk](https://github.com/uxjulia/CrossInk)). "ON" / "OFF"

  | Normal | Bionic Reading | Guide Dots |
  | --- | --- | --- |
  | <img src="docs/images/reader/aids-normal.png" width="220" alt="A passage of Pride and Prejudice on an Xteink X3 with Reading Aids off."> | <img src="docs/images/reader/aids-bionic.png" width="220" alt="The same passage with Bionic Reading on: the opening letters of each word are set in bold."> | <img src="docs/images/reader/aids-guide-dots.png" width="220" alt="The same passage with Guide Dots on: a small dot sits centered in every space between words."> |

- **Inline Footnote Previews**: Preview the start of each footnote in brackets inline right after its mark in the text. "OFF" (default) / "ON"
- **Customise Status Bar**: Opens a submenu to configure every element of the reading status bar individually: status item position (Top / Bottom), chapter page count, **Printed Page Number** (default ON — shows the printed edition's page number in brackets when the book includes one), book progress percentage, title display (Book / Chapter / Hidden), battery, clock, **Clock Position** (Left / Right, shown when **Use Clock** is on), and upper and lower progress bars (Book / Chapter / Hidden, with thickness). The chapter page count and the Chapter progress bar cover the whole chapter as the table of contents lists it, even when the book splits that chapter into several files (many light novels start a new file at every illustration). A `~` before the total means part of it is still an estimate; it firms up as the rest of the chapter is laid out. The page a book or chapter opens on is shown before the chapter is laid out to its end; a page of text keeps its `~` until you turn the page. On/off items are switches; the others step to their next value with **Confirm**. The preview under the list shows the result.

  <img src="docs/images/settings/status-bar.png" width="240" alt="The Customise Status Bar screen on an Xteink X3: toggles and selectors for Status Items Position, Chapter Page Count, Printed Page Number, Book Progress Percentage, Title, Battery, Clock, Clock Position, and Upper and Lower Progress Bars, with a live Preview box at the bottom showing battery, clock, chapter title, printed page, chapter page, percentage and progress bar.">

#### 3.7.3 Controls

- **Remap Front Buttons**: Reassign the physical function of each bottom-edge button. The screen prompts for the four roles in turn (**Back**, **Confirm**, **Left**, **Right**): press the physical front button you want for each role (a button already assigned to an earlier role cannot be picked twice). Once all four are assigned, the new layout saves and exits. Press side **Up** at any point to reset immediately to the default layout, or side **Down** to cancel without saving.

  <img src="docs/images/settings/remap-buttons.png" width="240" alt="The Remap Front Buttons screen on an Xteink X3 prompting to press a front button for Back, Confirm, Left and Right, with notes that Side button Up resets to default and Side button Down cancels.">
- **Bluetooth Remote**: A Bluetooth LE page turner (a remote that works in a keyboard mode: arrows, Page Up/Down, Space, Enter, or the volume keys) turns pages as **Page Forward** and **Page Back** do, so your button actions apply to it, its long press included. The screen has:
  - **Bluetooth Remote**: on or off; underneath, what the remote is doing ("Searching...", "Connecting...", its name once linked, "Paused while Wi-Fi is on"). Switching it on with no remote paired yet opens **Pair a Remote**.
  - **Pair a Remote**: a search of 15 seconds. Wake your remote (press one of its keys, or put it in pairing mode) and choose it from the list.
  - **Paired Remotes**: the remotes this device knows; choose one to forget it (with the keys taught to it).
  - **Remote Keys** (while a remote is linked): teach the linked remote which of its keys does what, for a remote whose keys the reader does not know, or turns the wrong way. Choose **Next Page**, **Previous Page**, either of them with **(Long Press)**, **Confirm** or **Back**, then press the remote's key within 15 seconds. A taught key presses that button, so your button actions apply to it as well; the remote's other keys that pressed the same button stop doing so, and the list shows **Default** where nothing is taught. **Use the Default** on a key's screen, or **Use the Default Keys** for all of them, undoes it. The keys are kept per remote, in `/.crosspoint/ble-remotes.bin` on the card.
  - **Swap Remote Keys**: for a remote whose keys turn the wrong way. It turns round only the keys the reader knows by itself, not taught ones.

  <img src="docs/images/ble/bluetooth-remote.png" width="180" alt="The Bluetooth Remote screen on a BOOX Picco: the Bluetooth Remote switch, off, then Pair a Remote, Paired Remotes with 0, Remote Keys (Teach the reader your remote's keys) and the Swap Remote Keys switch (For a remote that turns the wrong way).">

  A paired remote reconnects on its own. It keeps turning pages while the book syncs with KOReader in the background; on the LilyGo T5 S3, which has less memory, the remote is away for the few seconds of each sync and reconnects after it. On the X3 and X4 the remote works in a book and on this screen only: its memory is the screen's second buffer, which Home and the other screens need. In a book it comes on once the page is up. When a chapter is laid out for the first time, or a book opened again, the remote is away until the chapter is laid out and a few seconds more (about 9 seconds from the key press on the X3 for a chapter of 80 pages), and reconnects on its own; keys pressed in that time are lost. While it is on, text is drawn without its grey edges (Text Anti-Aliasing). On the X3 and X4 the radio is off whenever Wi-Fi is on (a KOReader sync, File Transfer, the OPDS browser, an update); elsewhere it is off while a Wi-Fi screen is open. After two minutes with no remote linked it stops until you open a book, press a key in one, or open this screen. A remote that has been away for a minute or so may have gone to sleep: press one of its keys to wake it (a Free2 still turns the page with that key once it has reconnected). Remotes that use Bluetooth Classic only (a Free2 on its phone firmware, for example) cannot link: these boards have Bluetooth LE alone.
- **Button Actions** (submenus — one per logical button: Back, Confirm, Left, Right, Up/Page Back, Down/Page Forward, Power): For each button, independently configure the **Short Press**, **Double Press**, and **Long Press** action. Available actions include: page forward/back, skip 10 pages, go home, sleep, force refresh, force fast refresh, open TOC, open bookmarks, toggle bookmark, footnotes, next/previous chapter, exit reader, open reader menu, open the reader bars (what a short **Confirm** opens in a book), toggle bionic reading, KOReader sync, cycle font size, larger/smaller text, cycle orientation (either direction), quick overrides, toggle touch navigation, toggle touch lock, back, confirm, toggle Dark Mode, toggle Bluetooth remote (on a device with Bluetooth; switching it on with no remote paired opens the pairing search), toggle auto page turn (an EPUB book turns its pages by itself every **Auto Turn (Seconds)**, set in the reader menu; the same action, **Confirm** or **Back** stops it), take screenshot, ignore, and — on devices with a light — toggle reading light, light brighter, light dimmer and open the light panel — plus light warmer and light cooler on a device with a warm/cool light. An action that switches on or off something the screen does not show (auto page turn, touch navigation, touch lock), from a key or a gesture, says what it did in a short message near the top of the screen, such as "Touch Lock: On", for two seconds, or until the screen's next change (a page turn, a move in a list) if that comes sooner. A key with a double press action waits a third of a second after its release, in case a second press follows, before it does its short press. A key whose double press skips 10 pages the way its short press turns one (Left and Right, by default) does not wait: it turns the page as soon as it is released, and a second press inside that third of a second skips the other nine pages.
- **Page Turn Buttons**: "Follow Book" (default) or "Fixed". In a book whose pages turn right to left (a vertical book, or a Hebrew, Arabic, Persian or Urdu book), Follow Book makes the **Left** and **Right** buttons follow the page: Left shows the next page and Right the previous one. Every direction-bound action you gave to Left or Right (short, double and long press: page back or forward, 10 pages back or forward, previous or next chapter) swaps the same way, and so do the actions of the left and right swipe zones on a touch device. Other actions, and the Up and Down buttons, never change. "Fixed" keeps Left as back and Right as forward in every book. The setting does not touch the taps, page swipes and progress bars below, which follow the page.
- **Button Actions Overview**: A read-only overview screen showing the current short/double/long press mapping for every button at a glance.

  <img src="docs/images/settings/button-actions-overview.png" width="460" alt="The Button Actions Overview screen on an Xteink X3, held sideways: a table listing Power, Back, Left, Right, Up, Down and Confirm buttons with their Short, Double and Long press actions.">
- **Touch Lock** *(touch devices only)*: Touch off everywhere, books included: page turns, the reader bars, gestures and the light panel. Read and navigate by the keys alone, with a hand resting on the glass. The keys keep working, the Home key of the X4 Pro, the LilyGo T5 S3 and the EEGO A4 among them, and touching the glass does not keep the device awake. Switch it off here, with a key bound to **Toggle Touch Lock**, or on the BOOX Picco with the slide switch set to "Touch". The BOOX Picco reaches this row by the keys only through a key bound to **Confirm** (a press of Power, unless you change it), so there Touch Lock stays off while nothing but touch could switch it off again: no key bound to Confirm or to **Toggle Touch Lock**, and the slide switch not set to "Touch". Taking the last of these away switches it off. "OFF" (default) / "ON".
- **Touch Navigation** *(touch devices only)*: Whether touch does anything outside the reader — list rows, covers, the home menu, the settings tabs, the on-screen button hints. The light panel pulled down over a book counts as the book and keeps touch. "ON" / "OFF". See **[Touch Controls](#5-touch-controls)**.
- **Touch Page Turn** *(touch devices only)*: How the reading page turns pages by touch — "Off", "Tap Zones", "Swipe", "Tap Zones (Inverted)", "Tap Zones + Swipe". It governs page turns only; the reader menu and the reading light stay reachable either way.
- **Tap Action** *(touch devices only)*: Whether tapping a list row opens it straight away — "Activate immediately" (default) — or first selects it, "Select, then activate". A reader set up before 2.55 keeps the choice it had saved.
- **Gesture actions** *(touch devices only)*: One entry per gesture — the sideways swipes, the four edge swipes (left and right edge columns, up and down), the two ten-page zone swipes, the five tap zones, the same five as long taps, the four corner holds, pinch and rotation — each assigned an action from the same list the buttons offer. See **[Touch Controls](#5-touch-controls)**.
- **Gesture overview** *(touch devices only)*: A read-only screen drawing the tap, hold and swipe zones with your current assignments in them. Generated from live settings, so it is the authority if the documentation disagrees.
- **Slide Switch** *(BOOX Picco only)*: What the slide switch turns on and off: "Reading Light" (default), "Dark Mode", "Nothing" or "Touch" (off is **Touch Lock**). Its position counts at start-up and each time it moves; in between, the light, Dark Mode and Touch Lock can still be changed on the screen.
- **Tilt Page Turn** *(X3, X4 Classic and BOOX Picco)*: Turn pages with a quick flick of the device: tilt it and bring it back. Sub-settings:
  - **Tilt Page Turn**: "ON" / "OFF"
  - **Tilt Direction**: "Left / Right" (default), a twist that moves the right or the left edge away from you; or "Forward / Back", the top edge tipped away from you (forward) or toward you (back). Both follow the reading orientation.
  - **Tilt Right / Forward**: what a flick to the right, or forward, does: "None", "Next Page" (default), "Prev Page"
  - **Tilt Left / Back**: what a flick to the left, or back, does: "None", "Next Page", "Prev Page" (default)

  <img src="docs/images/motion/tilt-page-turn.png" width="360" alt="The Tilt Page Turn settings on an Xteink X3: Tilt Page Turn switched on, Tilt Direction Forward / Back, Tilt Right / Forward Next Page, Tilt Left / Back Previous Page.">

#### 3.7.4 System

- **Language**: Set the system language. The interface is translated into 31 languages, among them Greek, Hebrew, Arabic and Persian. Hebrew, Arabic and Persian text reads right to left, while the menus keep their left-to-right layout and the arrows point the way the buttons sit. Every language but English reads its pack from the card: picking one whose pack is missing offers to download it (see **[Interface languages](#interface-languages)**), and until it is there the interface stays in English.
- **Keyboard Layouts**: Which layouts the on-screen keyboard offers, each named in its own language: English (QWERTY), Français (AZERTY), Deutsch (QWERTZ, with ä, ö, ü and ß), Español (with ñ), ЙЦУКЕН for Русский, Українська, Беларуская and Қазақша, and עברית (Hebrew), العربية (Arabic) and Ελληνικά (Greek). Press **Confirm** on a row to switch it on or off. Until you change anything here, the keyboard offers your system language's layout plus English (a Hebrew or Arabic interface opens on its own layout; Persian, which has no layout of its own, on English); Greek, which is not a system language, is offered once switched on here.
  - Once two or more layouts are on, the keyboard shows a globe key that switches to the next one.
  - One Latin layout always stays on, because web addresses and passwords need one; its row then reads "Default" and cannot be switched off.
  - On the keyboard, hold **Confirm** on a key (or long-press it on a touch screen) for its alternate letter, such as an accented one, Ukrainian ґ, the extra Kazakh letters or a Greek vowel with its accent (ά έ ή ί ό ύ ώ; ΐ and ΰ on the ϊ and ϋ keys), or for the other case. Holding **Confirm** on Delete clears the whole text. Shift applies to the next letter only, and `-`, `=`, `.` and `,` are on the symbols page (**?123**).
  - Text that starts with a Hebrew or Arabic letter runs right to left in the entry field, and in cursor mode **Left** and **Right** move the cursor the way the text runs.
- **File Visibility** (submenu):
  - **Show Hidden Files**: Show files and folders whose names start with `.`, in the Library's Books tab, All Files and the web interface's file manager. The Library never lists the reader's own `.crosspoint` folder or the card's system folders. "ON" / "OFF"
  - **Show File Extensions**: Show file extensions in the Library and All Files. "ON" / "OFF"
  - **Book view**: How the Library's [Books](#33-library-screen) tab shows books. "Filenames" / "Details" / "Covers"

**Network**:
- **WiFi Networks**: Add, remove, and connect to WiFi networks. If WiFi was switched on here, leaving the screen returns to Settings (after a quick restart on the X3 and X4, see [Leaving a Wi-Fi screen](#365-leaving-a-wi-fi-screen)).
  - Whenever the reader needs WiFi, it first tries the network it last connected to, then any other saved network in range, strongest first. While it does, **Back** cancels and **Confirm** stops it and shows the network list.
  - To join a network that does not broadcast its name, choose **Add hidden network...** at the end of the list and type its name (SSID). A password saved for that name is reused; otherwise you are asked for one (leave it empty for an open network). While it connects, **Back** abandons the attempt and returns to the list.
- **KOReader Sync**: Configure and authenticate KOReader progress sync. See [KOReader Sync Quick Setup](#377-koreader-sync-quick-setup).
- **OPDS Servers**: Manage OPDS libraries. See [OPDS Servers (Multiple Libraries)](#375-opds-servers-multiple-libraries).

**Tools**:
- **Clock Settings** (submenu):
  - **Use Clock**: Enable the software clock. "ON" / "OFF"
  - **Clock Format**: "24h" / "12h"
  - **First Day of Week**: The day the calendar and the week's reading on the Home screen start on. "Monday" (default) / "Sunday" / "Saturday"
  - **Timezone**: Pick your timezone from a full-screen list of 86: named places and regions that follow their own daylight-saving rules, fixed UTC offsets for anywhere the list misses, and plain UTC.
  - **NTP Server**: Custom NTP time server asked first when syncing the clock over Wi-Fi; leave empty to use the built-in servers.
  - **Detect Timezone**: Auto-detect timezone via IP geolocation (requires WiFi).
  - **Sync Time**: Sync the clock via NTP (requires WiFi). Afterwards it returns to Clock Settings, after a quick restart on the X3 and X4, like every other screen that uses WiFi.
- **Weather Settings**: Configure the Open-Meteo weather panel shown on the Home Screen and the [Weather screen](#39-weather-screen). **Location** searches for a city: pick one of the matches with **Confirm**, or press **Back** to keep the current location. A search with no matches says so instead of returning silently.
- **All Files**: Browse every file on the SD card, not just books: images, cover and `.opf` files, firmware images and anything else. It works like the Library's [Books](#33-library-screen) tab: **Confirm** opens a book or image, and on any other file it opens the menu, where you can **Move to folder** or **Remove** it. Images offer **Set Sleep**, which makes the image your sleep screen. Moving or removing a book here moves or removes that file only, not the cover and `.opf` beside it. **Back** at the top folder returns to Settings.

**System**:
- **Skip HTTPS validation (risky)**: Skip TLS certificate verification on HTTPS servers (useful for self-hosted OPDS or KOReader sync servers with self-signed certificates; less safe). Firmware update downloads from GitHub always verify certificates regardless. "OFF" (default) / "ON"
- **Clear Reading Cache**: Clear every book's cache on the SD card: its index, laid-out chapters, images and covers, which the reader builds again the next time the book is opened. It asks **Keep bookmarks and reading progress?** **Keep** leaves each book's reading position, bookmarks, link **Back** history and its own settings (those set with **This book only** or in the reader menu), so a book opens again where you left it, as you left it. **Reset** deletes those too, and the books' entries leave **Bookmarks**. **Cancel** (or **Back**) clears nothing. **Delete Book Cache**, in the Library's options and in the reader menu, does the same for one book and asks the same question.
- **Repair Screen**: Clears ghosting left behind by fast page refreshes, by driving every pixel hard between black and white several times. Takes about 20 seconds and deletes nothing. A maintenance action, not a fix for ghosting while you read.
- **System Information**: Display device info (firmware version, hardware, memory, SD card; on an [experimental board](#experimental-boards), **Board support: Experimental**). Boards with a battery fuel gauge also show remaining / full / design capacity (mAh) in the Battery section (labelled **Left / full / design**). SD card space is refreshed on demand by pressing **Confirm** (the default; can be amended individually under **Settings → Controls → Button Actions**). When it runs to more than one page, the header shows the page ("1 / 2") and the page buttons move between pages, wrapping round at the ends. How many pages there are depends on the orientation.
- **Reading Statistics**: View reading stats (streaks, time read, pages/min, per-book ETA, sparkline history). Also on the Home screen as **Reading Stats**. To forget one book, open it under **All books** and press **Confirm** (**Remove**); its reading time comes out of the totals and the book file itself is untouched. Not offered for the book you currently have open. The web dashboard's **Stats** page has the same **Remove from stats** button in each book's expanded row.
- **Minimum Session Time**: A reading session shorter than this is not counted: not its time, pages, progress, day toward your streak or "last read". A book the reader opens again at start-up and that you leave a few seconds later leaves no trace. A session that runs past midnight is measured as a whole. "Off" / "10 s" / "30 s" (default) / "1 min" / "2 min"
- **Idle Time Threshold**: The most time one page counts toward your reading. A page you stay on longer, or a book left open until the reader goes to sleep, counts only this much: the rest is idle time. "30 s" / "1 min" / "90 s" (default) / "2 min" / "5 min" / "10 min"

**System Update** (submenu):
- **Check for Updates**: Check for and download Witch Reader firmware updates over WiFi. When a newer release is found, the question to update shows the release's title and the first few lines of its release notes, so you can see what it brings before you install it. The download is always checked against the certificate of GitHub's servers (**Skip HTTPS validation** does not apply), and the firmware against the SHA-256 checksum the release lists, before the reader switches to it. When the firmware is up to date, or you decline its update, the same screen goes on to the [language and hyphenation packs](#language-packs) on the card: a line under the versions says they are up to date, or how many have an update, and then asks whether to update them now. **Update** installs them in the Font Manager, which returns to Settings when you leave it. A pack has an update when its size or its checksum differs from the Font Manager's list, so the interface language pack the reader wrote to the card on its first start after 2.40 or 2.41RC is offered as an update too. Leaving this screen ends its WiFi as described under [Leaving a Wi-Fi screen](#365-leaving-a-wi-fi-screen); after a firmware update the reader restarts into it.
- **Include Beta Updates**: Whether to include release-candidate builds in update checks. "ON" / "OFF"
- **SD Card Firmware Update**: Flash a firmware `.bin` file from the SD card. Press **Confirm** on a file to flash it. The **Options** button hint in the file picker opens a smaller menu than the Library's: the sort and visibility options, **Search**, **Search all folders**, and **Remove** to delete a `.bin` you no longer need. Use the release's `firmware*.bin` here, not a `full-install-*.bin`.

These updates replace the firmware only. The device's boot loader and partition table stay as they are. If the
interface stays in English although your language's pack is on the card (an X4 Pro updated from its original
firmware), when an X3 or X4 says it runs in [emergency mode](#8-troubleshooting-issues--escaping-bootloop), or to give
an X3 or X4 the faster-waking boot loader, use the **Full install** of the
[Witch Reader flasher](https://jpirnay.github.io/witchhunt-reader/) once, from a computer. It keeps the SD card. The
page lists what it resets in the device's own memory.

A **BOOX Picco** installed with the flasher's **Update only** keeps Onyx's partition table, which has room for one
firmware only: there is nowhere to put an update while the running one is in use, so **Check for Updates**, **Include
Beta Updates** and **SD Card Firmware Update** are not offered, and each update comes from the flasher's **Update only**
again. A Picco given Witch Reader's partition table with the **Full install** updates itself like the other devices.
See the [README](README.md#installation) for the choice between the two.

To go back to an earlier release, pick it under **Release** in the flasher: it offers the latest release and the four
before it, and under **Show pre-releases** any newer pre-release. Settings added after the release you go back to are
dropped when it saves the settings, so after the next update they may be back at their defaults.

#### 3.7.5 OPDS Servers (Multiple Libraries)

Witch Reader supports saving multiple OPDS servers and switching between them when browsing catalogs.

1. Open **Settings -> System -> OPDS Servers**.
2. Select **Add Server** to create a new entry, or select an existing server to edit it.
3. Configure these fields:
   - **Server Name**: Optional display name (for example, "Home Calibre" or "Public Catalog").
   - **OPDS Server URL**: Full catalog root URL (for Calibre Content Server, usually ends with `/opds`).
   - **Username / Password**: Optional credentials for authenticated servers.
4. Use **Delete Server** inside a server entry to remove it.
5. Below the server list, two download settings apply to all OPDS servers:
   - **Download folder**: Where downloaded books are saved on the SD card (defaults to the SD card root).
   - **Filename format**: How downloaded books are named — **Author - Title** (default), **Title - Author**, or **Title**.

Behavior notes:

- You can store up to 8 OPDS servers.
- OPDS authentication supports HTTP Basic auth. If you use Calibre Content Server with authentication enabled, set it to Basic (not Digest).
- When the server turns the username or password down, the browser says **Authentication failed**.
- A catalog without a username and password is opened even when its HTTPS certificate cannot be checked against the reader's certificates: nothing secret goes over that connection, so the reader continues without the check (and notes it in the log). A catalog with a login is always checked, unless **Skip HTTPS validation** is on.
- Saved OPDS and KOReader passwords are stored scrambled on the SD card and keep working when the card moves to another reader.
- A catalog's login goes to the catalog's own server only. A feed that links to books or covers on another host (a mirror, say) gets those without the login.

You can also manage OPDS servers from the web interface while in File Transfer mode:

1. Connect to the device web UI.
2. Open `http://<device-ip>/settings`.
3. Use the **OPDS Servers** card to add, edit, or delete entries.
For web-based WiFi network management, see [Web Settings (WiFi + OPDS)](#376-web-settings-wifi--opds).

**Browsing a catalog.** Open it from **File Transfer → OPDS Browser**. The catalog follows **[Moving through lists](#moving-through-lists)**.
A short **Left** opens **Search** when the catalog offers one, and a short **Right** opens **Info**
for the selected book. Where either does not apply, that button does nothing on a short press,
and its hint shows only the arrow. Hold **Left** / **Right**, or swipe on a touch screen, to page
through a long catalog; **Up** / **Down** move one row. **Confirm** opens a folder or downloads a
book. When a book comes in several formats, you choose one from a short list that works the same
way. A book the catalog offers only in formats the reader cannot open (PDF or MOBI, say) is still
listed, with **Format not supported** in place of its author; **Confirm** on it says so in a box, which the
next press, tap or swipe takes down.

#### 3.7.6 Web Settings (WiFi + OPDS)

While in **File Transfer** mode, the web settings page has **Wi-Fi networks** and **OPDS servers** in its menu, to manage both.

1. On device: open **File Transfer** and connect to WiFi.
1. In a browser, open `http://<device-ip>/settings` or `http://crosspoint.local`.
1. In **Wi-Fi networks**, add, edit, or delete saved network entries (SSID + optional password).
1. In **OPDS servers**, add, edit, or delete OPDS catalogs.

Behavior notes:

- Passwords are never shown back in the web UI after saving.
- Leaving Password blank while editing keeps the existing saved password, unless the edit renames the network or moves the OPDS catalog to another server (another host name or port): then the reader drops the password, and the field says so while you type. Type the password again to keep the login. The KOReader sync server URL works the same way. Details: [Web Interface Guide](./docs/webserver.md#wi-fi-networks-and-opds-servers).
- The web UI can save hidden-network SSIDs. On the device, join one through **Add hidden network...** in the network list; its saved password is reused.

#### 3.7.7 KOReader Sync Quick Setup

Witch Reader can sync reading progress with KOReader-compatible sync servers automatically and bidirectionally. It also interoperates with KOReader apps/devices when they use the same server and credentials.

##### Option A: Free Public Server (`sync.koreader.rocks`)

1. Go to **Settings → System → KOReader Sync**.
2. Set **Sync Server URL** to `https://sync.koreader.rocks` (or leave it empty — the default points to the same server).
3. Enter your **Username** and **Password**.
4. Select **Register** to create a new account on the server — Witch Reader handles the registration on-device, including the required MD5 password hashing. If the username is already taken, choose a different one and try again.
5. Once registration succeeds, select **Authenticate** to confirm the credentials are working.

Already have KOReader Sync credentials? Skip **Register** and go straight to **Authenticate**.

##### Option B: Self-Hosted Server (Docker Compose)

1. Start a sync server on your computer or home server:

```bash
mkdir -p kosync-quickstart && cd kosync-quickstart

cat > compose.yaml <<'YAML'
services:
  kosync:
    image: koreader/kosync:latest
    ports:
      - "7200:7200"
      - "17200:17200"
    volumes:
      - ./data/redis:/var/lib/redis
    environment:
      - ENABLE_USER_REGISTRATION=true
    restart: unless-stopped
YAML

docker compose up -d
```

> [!NOTE]
> Set `ENABLE_USER_REGISTRATION=false` after creating your accounts to prevent unexpected registrations.

2. On the device, go to **Settings → System → KOReader Sync**:
   - Set **Sync Server URL** to `http://<server-ip>:17200` (or `https://<server-ip>:7200` for the TLS listener).
   - Enter your **Username** and **Password**.
   - Select **Register** to create the account directly from the device.
   - Select **Authenticate** to confirm.

##### Using sync while reading

Press **Confirm** and open **Progress** (the dial) in the reader bars: **Pull** and **Push** there do
the first two of these. All three are in the reader menu's **Sync** tab (**Confirm**, then **More**):
- **Pull progress from other devices** — jump to the position stored on the server.
- **Push progress from this device** — send the current position to the server.
- **Compare progress with other devices** — show which side is further on and let you choose. A long **Confirm** while reading does the same.

On every device but the X3 and X4 the **Sync** tab is there before an account is set up: its one row, **KOReader Sync**, opens the KOReader settings over the book, and with an account entered the tab offers the three rows above.

A synced position lands on the exact page, in both directions, when the page starts in text, and which side is further is decided by chapter and paragraph rather than by percentage. To fetch your progress before a book opens, hold **Confirm** on it in the Library, or choose **Fetch Progress & Open** in its options menu.

##### Sync options

Under **Settings → System → KOReader Sync**, two behavior settings control how books are matched and how conflicts are resolved:

- **Document Matching**: How a book is identified on the sync server — **Filename** (matches by file name) or **Binary** (matches by a partial MD5 hash of the file contents, matching KOReader's default so renamed copies still sync).
- **Sync Conflict**: What happens when the server and the device are at different places — **Ask every time** (shows both positions and lets you choose) or **Use furthest** (automatically keeps whichever position is further on in the book).

##### Automatic sync

**On Closing a Book** sends your position to the server when you close a book: "Always", only after a session of at least a set number of pages, or "Never".

On every device but the **X3** and **X4**, sync can also run in the background. That is useful if you read on more than one device and rarely close a book. These options sit in the **Automatic Sync** submenu of the KOReader Sync settings, and all of them are off by default:

- **Receive → On Wake**: Fetch the position from the server when the device wakes.
- **Send → While Reading**: Send your position every set number of pages, or "Never".
- **Send → On Sleep**: Send your position when the device goes to sleep.
- **Send → On Closing a Book**: As above.
- **Status Bar → Show Sync Indicator**: Show a small indicator in the reader's status bar while a background sync is running.

A background sync leaves WiFi on if the screen you are using needs it. The X3 and X4 do not have enough memory to sync in the background, so they offer **On Closing a Book** only.

##### Sending the book's details

**Send Document Metadata** (off by default) adds the book's details to every position it sends: its file name, title and authors, and, when the book gives them, its ISBN, Amazon ASIN, series and number in the series. A self-hosted server can use them to recognise the book; KOReader's own server ignores them. The ISBN, ASIN and series come from the Library's record of the book, so a book that has never been shown in the Library sends only its file name, title and authors. A book's `.opf` metadata file overrides them as it does its title.

### 3.8 Sleep Screen

The **Sleep Screen** setting controls what is displayed when the device goes to sleep:

| Mode | Behavior |
|------|----------|
| **Dark** (default) | The Witch Reader logo on a dark background. |
| **Light** | The Witch Reader logo on a white background. |
| **Custom** | A custom image from the SD card (see below). Falls back to **Dark** if no custom image is found. |
| **Cover** | The cover of the currently open book. Falls back to **Dark** if no book is open. |
| **Cover + Custom** | The cover of the currently open book. Falls back to **Custom** behavior if no book is open. |
| **Page Overlay** | A transparent PNG composited over the current reader page — book content shows through the alpha channel. |
| **Quick Resume** | A minimal screen; waking the device returns to reading immediately. |
| **None** | A blank screen. |

The **Sleep Image Selection** setting controls whether custom images are chosen **randomly** or **sequentially**.

When the device goes to sleep from a book, **Sleep Screen Info Overlay** can add a band along the bottom of the sleep image with the book's title, author and progress, in white, grey or black.

#### Cover settings

When using **Cover** or **Cover + Custom**, two additional settings apply:

- **Sleep Screen Cover Mode**: **Fit** (scale to fit, white borders) or **Crop** (scale and crop to fill the screen).
- **Sleep Screen Cover Filter**: **None** (grayscale), **Contrast** (black & white), **Inverted** (inverted black & white), **Adaptive** (stretches the picture between its own darkest and lightest points), or **Equalize** (spreads the tones by how much of the picture carries them).

#### Custom images

To use custom sleep images, set the sleep screen mode to **Custom** or **Cover + Custom**, then place images on the SD card:

- **Multiple Images (recommended):** Create a `.sleep` directory in the root of the SD card and place any number of `.bmp` or `.png` images inside. (A directory named `sleep` is also accepted as a fallback.)
- **Single Image:** Place a file named `sleep.bmp` or `sleep.png` in the root directory. While it is there, it is shown instead of the images in the `.sleep`/`sleep` directory.
- **Weather forecast:** Each time the **Weather** screen fetches a forecast, it saves the screen, without its button hints, as `sleep/weather.bmp`, so it joins the custom images. It shows sideways, as the Weather screen does. Deleting the file only lasts until the next fetch.
- **From a plugin:** a community plugin such as **Month Wallpaper** fetches a new `sleep.bmp` each time the reader goes to sleep, joining your last Wi-Fi network for it (not under 20 % battery). Sleep then takes as long as the download. On the X3 and X4 the reader shows the sleep screen first, restarts twice while it fetches, and shows the new picture after; a book's cover stays as it is. The reader looks asleep meanwhile: **Power**, pressed as you would to wake it, wakes it as from sleep, and the fetch waits for the next time. The press stops a download under way; only while the reader is still finding the server or connecting to it does the wake wait for that to end. See [Plugins](./docs/webserver.md#11-plugins).

A BMP image is placed by **Sleep Screen Cover Mode** as a cover is. **Fit** shows it whole, centred, scaled down if it is larger than the screen. **Crop** fills the screen with an image that is larger than it both ways. An image larger than the screen one way and smaller the other (an X4-sized picture on the X3) is cut only where it runs over the edge and centred the other way, since images are never scaled up.

If the picked image cannot be shown, for example a damaged PNG, the next one in the folder is tried, up to three in all, before the default sleep screen is shown.

> [!TIP]
> For best results:
> - Use PNG (with alpha channel for Page Overlay mode) or uncompressed BMP files with 24-bit color depth.
> - Use your device's screen resolution, held upright: 480×800 on the X4, X4 Pro, X4 Classic and BOOX Picco, 528×792 on the X3, 540×960 on the LilyGo T5 S3, 240×416 on the Murphy M3, 552×768 on the EEGO A4.

### 3.9 Weather Screen

<img src="docs/images/weather/weather-screen.png" width="560" alt="The Weather screen on an Xteink X3, held sideways. Top left: a cloud icon, 18 °C in large digits and Feels like 18°. Top right: Lisbon, Portugal, the date, and five days, each with a rain icon and its high and low. Bottom left: sunrise 07:18, sunset 17:23, wind 12 km/h SW, humidity 84 %, UV index 1 and precipitation 1.8 mm. Bottom right: a graph of the next 24 hours, the temperature as a line over bars for the chance of rain, with Monday marked at midnight. Updated 10:51 in the bottom corner, and the button hints down the left edge.">

**Weather** on the Home screen (or under **More**, if you moved it there) shows the forecast from [Open-Meteo](https://open-meteo.com) for the place set in **Settings → System → [Weather Settings](#374-system)**. The screen is held sideways:

- **Now**: the current weather's icon, the temperature, and what it feels like.
- **The days ahead**: the place and the date, then one column per day with its icon and its high and low. Three days by default; `forecastDays` in `/.crosspoint/weather_settings.json` takes 1 to 5.
- **Today**: sunrise, sunset, wind speed and direction, humidity, UV index, and the day's precipitation.
- **The next 24 hours**: the temperature as a line (scale on the left) over the chance of rain as bars (0–100 %, scale on the right). A line marks midnight.
- **Updated**: when the forecast was fetched. Every time on this screen is the place's own, so it differs from the device's clock when the place is in another time zone.

**Back** returns to Home, **Confirm** opens Weather Settings, and **Left** or **Right** fetches a new forecast. With no place set the screen says **No location set for weather**, and **Confirm** opens Weather Settings to pick one.

The screen opens on the last forecast fetched. It connects to WiFi for a new one when that forecast is 30 minutes old or more, or when the device cannot be sure of its age: that takes the time from a clock chip, or from the network since the device last started (waking from sleep is a start). The Xteink X4 has no clock chip, so after a sleep or a restart it fetches every time.

Each fetch also saves the screen as a [custom sleep image](#custom-images), `sleep/weather.bmp`.

---

## 4. Reading Mode

Once you have opened a book, the button layout changes to facilitate reading.

### Page Turning
| Action            | Default Buttons                      |
| ----------------- | ------------------------------------ |
| **Previous Page** | Press **Left** _or_ **Up**    |
| **Next Page**     | Press **Right** _or_ **Down** |

These are the default bindings. Side buttons (**Up** and **Down**) and front buttons can be remapped or have their short, double and long-press actions amended individually under **Settings → Controls → Button Actions** (there is no dedicated swap toggle).

By default, a short press of the **Power** button is ignored (or acts as **Confirm** on the BOOX Picco). You can amend it individually under **Settings → Controls → Button Actions → Power Button → Short Press** — for example, set it to **Next Page** or **Sleep**.

### Books that turn right to left
A book set vertically (**Vertical Text** in the **[Reader settings](#372-reader)**) is read the way a Japanese book is: its pages turn right to left. So are the pages of a book in a right-to-left language (Hebrew, Yiddish, Arabic, Persian, Urdu and the other Arabic-script languages), unless the book itself says its pages turn left to right, and of a book in another language whose publisher says they turn right to left. With **Page Turn Buttons** on "Follow Book" the Left button shows the next page and the Right button the previous one, and the chapter skips on a long press swap with them. Taps and swipes on a touch device follow the same direction (see **[5.3](#53-the-reading-page-taps-and-holds)** and **[5.4](#54-the-reading-page-swipes)**), the progress bars fill from the right, and the jump-to-percent screen moves from the right as well. The dictionary's word screen follows the columns: **Up** and **Down** move along the column, word by word and on into the next column, **Left** moves to the next column (the one to its left) and **Right** to the previous one (see [Dictionary](./docs/dictionary.md#looking-up-a-word)).

### Chapters cut after their heading
Some books (often ones converted with calibre) keep a chapter's heading, its number say, in a file of its own and the chapter's text in the next one. Every file of a book starts a new page, so such a heading used to stand alone on a page. The reader now shows it at the top of the chapter's first page, as the book's other chapters are, and counts the chapter's pages exactly from its first page. A bookmark you set on such a heading page is on the chapter's first page now. Books laid out vertically are left as they are.

### Chapter Navigation
* **Next Chapter:** Press and **hold** the **Right** (or **Down**) button briefly, then release (default).
* **Previous Chapter:** Press and **hold** the **Left** (or **Up**) button briefly, then release (default).

Chapter navigation is the default long-press action on **Left**, **Right**, **Up** and **Down**, and can be disabled or changed individually under **Settings → Controls → Button Actions** (for example, set Long Press to **Ignore**) to help avoid changing chapters by mistake.


### System Navigation
* **Leave the book:** Press **Back** to close the book and return to where you opened it: the **[Home](#31-home-screen)** screen, or the **[Library](#33-library-screen)** at the tab, the folder or author, and the row you opened it from. Holding **Back** does the same, unless you give the long press an action of its own under **[Controls](#373-controls)**.
* **Footnotes:** A tap on a note's mark (a number, `*`, `†`), the footnote button when the page has one link, or a note picked in **Footnotes** opens the note in a sheet over the page, in the book's font: along the bottom when the mark is in the upper half of the page, along the top when it is in the lower half, and never over the line that holds the mark, so the sentence that calls the note stays in view. The sheet's title names the note and, on a page with several, where it stands among them ("Note 2 · 2 of 3"). A note longer than half the screen has pages. The page keys (on a touch screen, a tap on either half of the note) turn them, go on past a note's last page to the page's next note and back past its first page to the previous one, and close the sheet past the page's last note or before its first. **Go to note** (**Confirm**) shows the note where it stands in the book; **Back**, or a tap on the page, closes the sheet. A long note is cut after about 4 KB, with "..." where it stops: **Go to note** shows the rest. A link that is not a note, such as a contents entry or a cross-reference, is followed as before, and so is a note whose text cannot be read.

  | Mark in upper half (sheet at bottom) | Mark in lower half (sheet at top) |
  | --- | --- |
  | <img src="docs/images/footnote-popup/x3-note.png" width="240" alt="Footnote popup on an Xteink X3: the mark for Note 1 is in the upper half of the page, so the sheet opens along the bottom titled Note 1 · 1 of 3 with Back, Go to note and next-note hints."> | <img src="docs/images/footnote-popup/x3-top-sheet.png" width="240" alt="Footnote popup on an Xteink X3: the mark for Note * is in the lower half of the page, so the sheet opens along the top titled Note * · 3 of 3 while the sentence calling it stays in view below."> |
* **Back after a link:** After you follow a link in the book, such as a footnote, **Back** first returns to the page you followed it from, step by step for the last three links. These steps are kept when the device sleeps or you close the book there.
* **Reader bars:** Press **Confirm** (the default; can be amended individually under **Settings → Controls → Button Actions** — or on a touch screen, tap the middle of the page or the status bar, which can be amended under **Settings → Controls → Gesture actions**) for two bars over the page, which stays in view between them. The top one leaves the book (**<**), shows the book's details (a tap on its title) and adds or removes a **[bookmark](#bookmarks)** on the page (the star, filled while the page has one). On a device with a reading light (X4 Pro, LilyGo T5 S3, Murphy M3, BOOX Picco) a sun beside the star opens the light panel. The bottom one has five tabs, an icon each:
  - **Navigation** (a list): **Select Chapter** opens the **[Table of Contents](#6-chapter-selection-screen)**, **Bookmarks** the pages you bookmarked, **Go to printed page** a page of the book's print edition (where the book numbers them), **Search** searches the book (**[below](#searching-the-book)**), and **Go Home** closes the book.
  - **Progress** (a dial): how far you are in the book and in the chapter and the time you have spent in the book, with buttons for the previous chapter, **Go to %** and the next chapter. With **[KOReader Sync](#377-koreader-sync-quick-setup)** set up, **Pull** fetches your position from the server and **Push** sends it there. On the Murphy held sideways there is no room for them; the reader menu's **Sync** tab has both.
  - **Layout** (**Aa**): below.
  - **Orientation** (a turning page): **Portrait**, **Landscape CW**, **Inverted** and **Landscape CCW**, the one you read in marked. On the X3 and BOOX Picco also **Auto-Rotate: On/Off**, which switches in place and takes effect when the bars close.
  - **More** (three dots) opens the reader menu.

  With the keys, **Left / Right** move along a row, **Up / Down** between the rows as they lie on screen, **Confirm** chooses, and **Back** (or a tap on the page) closes the bars. Closing a tab (its icon again, or **Back**) closes the bars as well.

  | Navigation | Progress | Orientation |
  | --- | --- | --- |
  | <img src="docs/images/reader/bars-navigation.png" width="220" alt="The reader bars on an Xteink X3 over Pride and Prejudice with the Navigation tab open: Select Chapter, Bookmarks, Search and Go Home."> | <img src="docs/images/reader/bars-progress.png" width="220" alt="The reader bars on an Xteink X3 with the Progress tab open: Book 49%, Chapter 2 / 94, Total time, chapter jump buttons with Go to %, and KOReader Sync Pull and Push buttons."> | <img src="docs/images/motion/orientation-tab.png" width="220" alt="The reader bars on an Xteink X3, held upright, over a page of Pride and Prejudice. The top bar shows a back arrow, the book's title and a star. Above the bottom bar's five tab icons, the Orientation tab is open: Portrait (selected), Landscape CW, Inverted, Landscape CCW, and Auto-Rotate: On."> |

* **Layout:** the font and how the page is laid out, with the page still in view above where the screen leaves room. **Font** goes round the fonts, starting with the book's own (**Book's fonts**, Publisher Fonts' All Text), then the built-in and the card's. **Size**, **Line spacing**, **Margin** (left and right) and **Darkness** step down and up with **-** and **+**; **Paragraph gap**, **Alignment**, **Hyphens** and **Book style** (the book's own CSS) change with one tap. **This book only** decides where the values go: on, they are this book's own and no other book changes; off, they are the global settings, which every book without its own follows, and the sheet shows those. Turning it off gives the book back to the global settings. The page is laid out again under the sheet at each change, in black and white while the bars are open (so **Darkness** shows once they close); a new size or spacing takes a few seconds the first time and is quicker when you step back to one you have used. On the X3 and X4 a new **Font** waits for the bars to close, marked **Font \*** until then, and the page keeps its font meanwhile: each font is first copied into the device's memory, which takes several seconds, and this way it happens once, for the font you end on. On a small screen the sheet takes the whole screen; on the Murphy held sideways there is no room for it, and **Layout** opens the reader menu instead. A key bound to **Open reader menu** under **[Controls](#373-controls)** still opens the menu directly.

  <img src="docs/images/reader/bars-layout.png" width="260" alt="The reader bars' Layout (Aa) sheet on an Xteink X3 over Pride and Prejudice: controls for Font, This book only, Size, Line spacing, Margin, Darkness, Paragraph gap, Alignment, Hyphens and Book style.">
* **Reader Menu:** Reach it through **More** in the reader bars (or bind **Open reader menu** to a button/gesture under **[Controls](#373-controls)**). Its entries are grouped into four tabs. While the tab bar is selected, **Confirm** moves to the next tab, and its button hint names that tab. **Hold Up / Down** to switch tabs: each opens where you left it. **Hold Back** to close the book as **Go Home** does; changes made in the menu are kept.
  - **Navigation**: **Select Chapter** ([Table of Contents](#6-chapter-selection-screen)), **Go to %** (percentage slider: **Left / Right** step 1%, **Up / Down** step 10%), **Go to printed page** (shown when the EPUB includes print page numbers: a digit-by-digit picker displaying the valid range — **Left / Right** move the digit cursor, **Up / Down** step ±1, double-press **Up / Down** step ±10), **Search** ([Searching the book](#searching-the-book)), **Auto Turn (Seconds)** (slider from 5 to 120 seconds that starts automatic page turning; press **Confirm**, **Back**, or a key bound to **Toggle Auto Page Turn** to stop), **Bookmark Page**, **Bookmarks** (once the book has one), **Footnotes** (when the page has links), and **Dictionary**.
  - **Settings**: Per-book overrides for this book only (Orientation, Embedded Style, Images, Font Family, Font Size, Publisher Fonts, Text Darkness, Bionic Reading, Guide Dots, Paragraph Alignment, Line Spacing, Vertical Text when applicable, Text Anti-Aliasing, Hyphenation, Normalize Font Size, and Inline Footnote Previews). Leaving an item on **Default** follows your global setting. Binding **Quick Overrides** to a button or gesture opens these same per-book overrides as a single compact overlay list without entering the full reader menu.
  - **Sync**: **Pull**, **Push**, and **Compare** progress with KOReader Sync (see [Using sync while reading](#using-sync-while-reading)); on touch boards without an account set up yet, offers **KOReader Sync** to configure one directly.
  - **Tools**: **Book info** ([Book Info Screen](#35-book-info-screen)), **Reading stats** (reading time, pages and pace for this book), **Mark as read** (opens the [Finished Book Screen](#finished-book-screen)), **Delete Book Cache**, **Take screenshot**, **Show page as QR** (encodes the text of the current page into a QR code so you can scan it onto a phone to copy, share, or translate — shows `...` below the code if the page had to be truncated to fit; press **Back** or **Confirm** to close), and **Go Home**.

  | Reader Menu — Navigation | Reader Menu — Tools |
  | --- | --- |
  | <img src="docs/images/reader/menu-navigation.png" width="220" alt="The Reader Menu Navigation tab on an Xteink X3 for Pride and Prejudice: Select Chapter, Go to %, Search, Auto Turn (Seconds), Bookmark Page and Dictionary."> | <img src="docs/images/reader/menu-tools.png" width="220" alt="The Reader Menu Tools tab on an Xteink X3: Book info, Reading stats, Mark as read, Delete Book Cache, Take screenshot, Show page as QR and Go Home."> |

  | Go to % | Go to printed page | Show page as QR |
  | --- | --- | --- |
  | <img src="docs/images/reader/go-to-percent.png" width="200" alt="The Go to % slider screen on an Xteink X3 at 49%, with instructions Left/Right: 1% Up/Down: 10%."> | <img src="docs/images/reader/go-to-printed-page.png" width="200" alt="The Go to printed page screen on an Xteink X3 showing 342 with the cursor underline beneath the tens digit, Range: 1 - 342, and Up/Down: ±1 (x2: ±10) Left/Right: digit."> | <img src="docs/images/reader/page-qr.png" width="200" alt="The Show page as QR screen on an Xteink X3 displaying a full-screen QR code encoding the current page's text."> |
* **Your place is kept by paragraph as well as by page.** If a book is laid out differently the next time you open it, for example after you changed the font size from outside the book or after a firmware update re-indexed it, it opens at the paragraph you were reading rather than at a page number scaled to the new length.

### Bookmarks
* **Bookmark a page** with the star in the reader bars' top bar, with **Bookmark Page** in the reader menu (its value reads **On** while the page has a bookmark), with a key or gesture bound to **Toggle Bookmark** under **[Controls](#373-controls)**, or, on a touch screen, by holding the bottom of the page. The same again removes it. A bookmarked page shows a star (**\***) in its status bar. A TXT book has no reader bars: bookmark its pages with a key or gesture bound to **Toggle Bookmark**, and list them with **Open Bookmarks**. Markdown and XTC books have no bookmarks.
* **This book's bookmarks:** **Bookmarks** in the reader bars' **Navigation** tab, or in the reader menu once the book has one. Each is listed by its chapter and page, or by the name you give it. **Confirm** goes to the page, **Left** renames the bookmark and **Right** deletes it.
* **Every book's bookmarks:** **Bookmarks** on the Home screen lists them all, under each book's title. **Confirm** opens the book at the page; renaming and deleting work as in the book.
* **A bookmark stays with its text.** In an EPUB, a bookmark remembers the text the page starts with. After you change the font, the size, the margins or the spacing, it moves to the page that now holds that text, a moment after the chapter is shown, and the jump from either list lands there too. A page number the Home screen's list shows is updated once you have read in that chapter. Bookmarks in TXT books keep their page number.
* **Clearing a book's cache** keeps its bookmarks when you answer **Keep** (see **Clear Reading Cache** under **[System](#374-system)**).

### Searching the book
Open **Search** from the **Navigation** tab of the reader bars or from the reader menu, type what you are looking for and press **OK**. In the dictionary's word selection, holding **Confirm** on a word searches the book for that word.

* **What it matches:** upper and lower case are the same, and so are letters with and without accents (*cafe* finds *café*, *strasse* finds *Straße*), straight and curly quotes, and the kinds of dash. A line break, inline formatting or a hyphenation point inside the text do not get in the way; the end of a paragraph does. **Whole words** (the list's second row) leaves out a match inside a longer word: *the* then no longer finds *theory*.
* **Where it looks:** from the page you are on to the end of the book, then from the start back to that page. It reads the book chapter by chapter, with the progress in the list's title; **Back** stops it and keeps what it has found. It stops by itself after 1,000 matches, shown as **1000+**; the matches are kept on the card while the search is open, so even a single letter costs the reader no memory.
* **The list:** each match with the words around it, its chapter and how far into the book it lies. The first row searches again (for something else, or the same).
* **A match on the page:** choosing one opens its page with the match outlined, as are any other matches on that page. The button hints step through the matches: **Left** and **Right** go to the previous and the next one, **Confirm** (shown as the match's number, such as **3/12**) returns to the list, and **Back** ends the search and leaves you on that page. The page shows in black and white while the hints are up and gets its gray again once the search ends.
* **Back to where you were:** the page you started from is kept as after following a link, so **Back** once the search has ended returns to it.

| Search results | Match on the page |
| --- | --- |
| <img src="docs/images/reader/search-results.png" width="240" alt="In-book search results for pride in Pride and Prejudice on an Xteink X3: header showing 59 matches, Search and Whole words rows, and excerpts with percentage and chapter title."> | <img src="docs/images/reader/search-match.png" width="240" alt="A search match on the reading page on an Xteink X3: the word pride outlined in a box with bottom hints for Back, 1/59, Left and Right."> |

### Finished Book Screen

Turning past the last page of a book — or choosing **Mark as read** in the reader menu's **Tools** tab or in the Library's options menu — opens the **Book finished!** screen:

* **Next book to read:** When another book follows in the same series (or next in the folder), its cover, title and author are shown at the top, with an **Open** row to start it straight away.
* **Go back to Home:** Closes the book and returns to the Home screen (**Back** does the same).
* **Find more by this author:** When an OPDS server is configured and the book names an author, opens your OPDS catalog searching for that author.
* **Remembered toggles** (applied when you choose one of the actions above, and saved for the next book you finish):
  * **Move finished book to /COMPLETED:** Moves the finished book (along with its sidecar cover and `.opf` file) into `/COMPLETED` on the SD card.
  * **Forget book:** Removes the book from **Recent** on Home and in the Library (the file stays on the card).
  * **Sync progress to KOReader:** Pushes 100% completion to your KOReader sync server before leaving (shown when KOReader Sync is configured).

<img src="docs/images/reader/finished-book.png" width="240" alt="The Book finished! screen on an Xteink X3 showing Next book to read (The Odyssey by Homer with cover), Go back to Home, Open next book, Find more by this author (OPDS Search), and toggles for Move finished book to /COMPLETED, Forget book, and Sync progress to KOReader.">

### Protected books

Books borrowed or bought with **Adobe DRM** (most library loans, such as Onleihe or Libby, and shops' "Adobe
DRM" titles) open once their key is on the reader. Books with only a watermark need nothing: copy them on like any
EPUB.

- The key comes from the community plugin **Protected Content** in the web interface (see
  [Plugins](./docs/webserver.md#11-plugins)). Sign in with your Adobe ID, upload the `.acsm` file the library or shop
  gives you, and fetch the book. The plugin puts the book beside its key (`Book.epub.key`) and its licence
  (`Book.epub.rights`). The plugin has been tried against a test Adobe service, not yet with a real account.
- The key belongs to this reader: the same card does not open the book in another reader.
- A loan stops opening when it ends. A reader that has not had the date since it was reset asks for one Wi-Fi
  connection before it opens a loan.
- Setting the clock back does not reopen an ended loan: the reader remembers the latest date it had from the internet
  or its clock chip. A date a browser gives it in hotspot mode is used only while it is set and is not remembered, so a
  computer with the wrong year cannot end your loans for good; if one did on an older firmware, the next Wi-Fi
  connection puts it right.
- When a protected book does not open, the reader says why (no key, another reader's key, the loan has ended, no
  date, a book it cannot read) and goes back.
- Moving or deleting the book on the reader moves or deletes its key and licence with it. Moving or renaming it in
  the web File Manager, over WebDAV or with the serial transfer takes them along too; a move over USB does not, so
  move `Book.epub.key` and `Book.epub.rights` with the book there.
- What the reader keeps of a protected book on the card (its laid-out pages, pictures and fonts) is enciphered with a
  key that belongs to this reader: copied off the card, it cannot be read. A protected book first opened by an older
  firmware has that cache made again the next time you open it or see it on Home; where you were, your bookmarks and
  the book's own settings stay.

### Text Shaping, RTL, CJK & Vertical Formatting

Small ESP32 e-readers often treat text as a flat sequence of pre-rendered bitmaps, which breaks as soon as a book uses joining letters, stacked vowel marks, mixed left-to-right and right-to-left lines, or vertical columns. Witch Reader runs its full layout, bidirectional, and OpenType shaping pipeline on **every supported board** — including the no-PSRAM ESP32-C3 Xteink X3 and X4 (all screenshots below come straight from an X3).

#### Complex Script Shaping (Arabic, Indic, Burmese)

When a chapter is prepared for the first time, Witch Reader runs an OpenType GSUB/GPOS shaper (ported from HarfBuzz 14.5) over the book's TrueType font and stores the shaped glyph runs in the chapter cache on the SD card, so subsequent page turns draw straight from the cache with no shaping delay:

* **Arabic, Persian & Urdu (18+ Arabic-script languages):** Covers all three Unicode Arabic blocks (`U+0600–06FF`, Arabic Supplement `U+0750–077F`, and Arabic Extended-A/B `U+0870–08FF`) with full contextual joining, cursive attachment (`curs`), UTR #53 modifier mark reordering, and GPOS mark-to-base/mark-to-mark placement matching HarfBuzz across the shipped Noto fonts. Selects OpenType language-system tags (`ARA`, `FAR`, `DRI`, `URD`, `PAS`, `SND`, `UYG`, `KUR`, `KSH`) from the book's language metadata; shapes **all** Unicode Arabic number signs (`۝` end-of-ayah, year, footnote, page, samvat, pound/piastre) around European, Arabic-Indic, and Extended Arabic-Indic digits; merges styled/colored standalone diacritic spans back onto their base letter (important for tajweed-colored Qurans); keeps up to 16 code points of cluster context across inline `<span>` cuts so ligatures (`الله`, `لا`) stay whole; and preserves meaningful Persian/Urdu `ZWNJ` half-spaces and `ZWJ` joiners while still stripping watermark runs.
* **Indic scripts (10 scripts) & Burmese (18 Myanmar-script languages):** Forms consonant conjuncts, half-forms, reph, stacked consonants and kinzi, keeps meaningful `ZWJ`/`ZWNJ` joiners intact, places vowel signs around their base, shapes Indic text embedded inside right-to-left paragraphs, and breaks lines cleanly at syllable boundaries (without inserting hyphens) when an Indic hyphenation pack is installed (12 languages) or in Myanmar-script text (Burmese, Mon, Shan, Karen, Rakhine, `pi-Mymr`, and others). Indic and Burmese book titles, chapter names, and TOC entries are also shaped in the UI when the book's font maps their script.
* **Automatic script fonts & script-aware e-ink stem fitting:** Opening a book in a script your current reading font lacks automatically switches to an installed Noto family for that script (or offers to download it from the **Font Manager**). TrueType outlines are fitted to the e-ink pixel grid using script-specific references — locking **Arabic** baseline joins (`ـ` tatweel) and verticals (`ل`, `ح`), **Devanagari** and **Bengali** shirorekha headlines (shifting marks above in lockstep), and **Myanmar** top lines onto crisp pixel rows.

#### Right-to-Left (Hebrew, Jewish Languages & Arabic) and Mixed Bidi

* **Full Unicode 17 Bidirectional layout & HTML/CSS isolation:** Honors HTML `dir="ltr|rtl|auto"`, `<bdi>`, `<bdo>`, and CSS `unicode-bidi` (`isolate`, `isolate-override`, `plaintext`) — even when publisher CSS is disabled — along with complete Unicode 17 bidi classes for Hebrew points, cantillation (`te'amim`), and Yiddish/Hebrew presentation ligatures (`U+FB1D–FB4F`, including Ladino varika `U+FB1E`), plus UAX #9 bracket-pair and mirroring fixes. Embedded English titles, numbers, percentages, and punctuation stay in the right reading order on **99.9%** of tested book lines.
* **Hebrew & Jewish language support:** Automatically detects **Hebrew** (`he` and legacy `iw`), **Yiddish** (`yi`), **Ladino / Judeo-Spanish** (`lad`), **Judeo-Arabic** (`jrb`), and any `*-Hebr` tag (while respecting script-subtag vetoes so `lad-Latn` stays Latin) for RTL layout, RTL page turns, and automatic `NotoSansHebrew` / `NotoSerifHebrew` font selection.
* **Reverent Hebrew Divine Name (`יהוה` → `ה׳`):** Automatically substitutes the Tetragrammaton with **`ה׳`** using the proper Hebrew **geresh** (`U+05F3`), matched in logical order before bidi reversal while transparently ignoring interleaved or trailing niqqud and cantillation marks — even when trailing marks cross an inline `<span>` boundary.
* **Complete right-to-left reading flow & calendar:** With **Page Turn Buttons** on *Follow Book* (the default), physical buttons, touch tap/swipe zones, 10-page skips, chapter progress bars (filling right-to-left), and **Go to %** all follow RTL book progression. **First Day of Week** under Clock Settings supports **Saturday** alongside Monday and Sunday for Arabic and Persian calendars and weekly reading stats.
* **Live-joined Arabic & RTL keyboard entry:** The on-screen keyboard entry field (search, bookmarks, Wi-Fi) joins Arabic letters live as you type (including `lam-alef` ligatures and isolated Hamza) and maps the caret, block cursor, and touch taps accurately between visual joined glyphs and logical text for both Arabic and Hebrew.

| Devanagari shaping (Hindi) | Hebrew RTL + mixed bidi, niqqud & `ה׳` | Arabic RTL OpenType shaping |
| --- | --- | --- |
| <img src="docs/images/languages/shaping-hindi.png" width="220" alt="A page of Premchand's Gaban in Hindi on an Xteink X3 set in Noto Serif Devanagari, showing shaped conjuncts, reph, vowel signs and connected headlines."> | <img src="docs/images/languages/rtl-hebrew-bidi.png" width="220" alt="A Hebrew bidirectional test page on an Xteink X3 set in Noto Sans Hebrew, showing mixed Hebrew with embedded English (The Book of Ruth), numbers (25, 3.50, 14%), pointed biblical Hebrew with niqqud and reverent ה׳ rendering."> | <img src="docs/images/languages/rtl-arabic.png" width="220" alt="A page of Jurji Zaydan's Rihla ila Urubba in Arabic on an Xteink X3 set in Noto Naskh Arabic, showing contextual OpenType letter joining, lam-alef ligatures, vowel marks and justified right-to-left lines."> |

#### CJK Support (Chinese, Japanese & Korean)

* **Region-accurate line breaking & typography:** Applies distinct punctuation compression rules for **Mainland Simplified Chinese (CLREQ)**, **Taiwan/Hong Kong Traditional Chinese & Classical Chinese (CLREQ)**, **Japanese (JLREQ)**, and **Korean (KLREQ)**, plus automatic CJK–Latin quarter-em spacing, kinsoku rules, a dedicated CJK line-spacing grid (1.2× to 3.0× text size), whole-character paragraph indents, `<ruby>` furigana/pinyin annotations, all 10 CSS `text-emphasis` styles (filled and open dot, circle, double-circle, triangle, sesame), Hangul Jamo NFC composition, and Vietnamese NFD canonical-order recomposition.
* **Interface & titles outside a book:** Downloadable CJK interface packs (**ChineseUI**, **ChineseTradUI**, **JapaneseUI**, **KoreanUI**) render CJK titles, authors, and chapters cleanly in the Library, Home, and Table of Contents.
* **CJK StarDict dictionaries:** Automatically extends the highlight across the longest matching dictionary headword starting at the cursor (up to 12 characters, skipping ruby readings) and displays both the longest match and up to two shorter prefix matches (see [Dictionary](./docs/dictionary.md#chinese-japanese-and-korean)).

#### Top-Down / Vertical Formatting (`vertical-rl`)

* **Automatic or manual vertical columns:** **Settings → Reader → Vertical Text** (*Automatic* by default; also toggleable per book in the reader menu) lays Chinese, Japanese, and Korean books out in vertical columns reading top-to-bottom, advancing right-to-left across the screen whenever the book's CSS or right-to-left page progression asks for it.
* **Vertical typesetting details:** Places furigana/ruby and emphasis dots alongside their columns, rotates brackets, quotes, ellipses, and dashes, shifts small kana (`っ`, `ゃ`, `ッ`, `ァ`) and punctuation (`、`, `。`) into their vertical cell positions, and sets CSS `text-combine-upright` (*tate-chu-yoko*, such as upright `13` in `第13章`) horizontally across a single character cell while turning longer Latin words and years sideways.
* **RTL navigation & vertical dictionary:** Pages turn right-to-left automatically, and in dictionary word selection **Up / Down** step down a column while **Left / Right** jump between columns.

| Horizontal CJK (Traditional Chinese) | Vertical Japanese: ruby & sideways Latin | Vertical Japanese: `tate-chu-yoko` & small kana |
| --- | --- | --- |
| <img src="docs/images/languages/cjk-chinese.png" width="220" alt="A page of Dream of the Red Chamber in Traditional Chinese on an Xteink X3 set in Noto Serif TC, showing CJK kinsoku line breaking and punctuation spacing."> | <img src="docs/images/languages/vertical-ruby.png" width="220" alt="Vertical Japanese (vertical-rl) on an Xteink X3 set in Noto Serif JP showing right-to-left columns, furigana ruby beside kanji, vertical quotation brackets, vertical link underline and sideways Latin text (Winterfell, 1998)."> | <img src="docs/images/languages/vertical-tatechuyoko.png" width="220" alt="Vertical Japanese on an Xteink X3 showing upright combined digits 13 in 第13章 (tate-chu-yoko), vertically positioned small kana, and rotated ellipses, dashes and brackets."> |

#### Multi-Script Dictionary Page, Keyboards & Search

* **Script-aware dictionary page with merged IPA:** Latin lookups draw in Noto Sans with ~100 IPA phonetic symbols; CJK lookups and bilingual definitions containing letters the dictionary font lacks automatically switch to the book's reading font (ignoring arrows, punctuation, and symbols so English entries keep their pronunciation font). All 26 Font Manager Noto script families (10 Indic scripts, Arabic, Hebrew, Myanmar — Sans and Serif/Naskh) carry the full **IPA phonetic alphabet** alongside Noto Latin, so bilingual dictionaries (e.g. English–Arabic, English–Hebrew, English–Hindi, English–Burmese) render both the target script and phonetic pronunciations cleanly in one font. Missing IPA symbols, StarDict dingbat bullets, and Oxford/PocketBookDic curved angle brackets fall back cleanly instead of drawing boxes.
* **Shaped HTML & plain-text definitions:** Both HTML (`sametypesequence=h`, up to 16 KB) and **plain-text** definitions containing Arabic, Indic, or Myanmar text run through the full EPUB shaping and bidi layout engine (and the footnote popup shares this path).
* **Cross-language lookup intelligence:** Word selection keeps shaped glyph runs whole and moves in reading order on RTL and vertical CJK pages. Lookups strip guillemets/CJK/fullwidth/Spanish punctuation, retry non-ASCII lowercase across Latin, Greek (including final `ς`), and Cyrillic, strip French elisions (`l’histoire` → `histoire`), retry without Hebrew niqqud/cantillation/Ladino varika or Arabic harakat (preserving shaddah, maddah, and hamza), try hyphenated compound parts, and offer **"Did you mean?"** fuzzy suggestions on a miss. *(Note: bilingual script switching checks the active book's reading font, so an English book using an English–Burmese or English–Arabic dictionary needs a reading font that covers that script.)*
* **11 on-screen keyboard layouts & folded book search:** Includes **Greek (`Ελληνικά`)**, **Hebrew**, **Arabic** (with live letter joining and visual-to-logical RTL caret), 4 Cyrillic layouts (Russian, Ukrainian, Belarusian, Kazakh), and 4 Latin layouts. In-book search automatically folds Latin accents (`café` ↔ `cafe`), ligatures and special letters (`ß` ↔ `ss`, `æ` ↔ `ae`, `œ` ↔ `oe`, `ø`/`ł`/`đ`/`ı`), Greek tonos/dialytika/final `ς`, curly quotes and dashes, and strips soft hyphens, `ZWJ`/`ZWNJ`, and bidi marks.

*(See also the 10-script gallery on the [README](README.md) showing English, Hebrew, Arabic, Hindi, Bengali, Tamil, Burmese, vertical Japanese, Chinese and Korean on an X3, [Dictionary](./docs/dictionary.md), and [Text Shaping](./docs/text-shaping.md) for the technical architecture.)*

#### How Witch Reader compares with CrossPoint, CrossInk and Matcha Reader

All four firmwares share the [CrossPoint Reader](https://github.com/crosspoint-reader/crosspoint-reader) lineage for compact ESP32 e-readers, but each focuses on different strengths. Verified directly against source on **2026-12-10** (`witchhunt-reader` `master` `d1c2205ed`, [CrossPoint](https://github.com/crosspoint-reader/crosspoint-reader) `develop` `485a00ca5`, [CrossInk](https://github.com/uxjulia/CrossInk) `development` `8d46f4617` / `main` `d53849e1c`, and [Matcha Reader](https://github.com/eszter007/matcha-reader) `develop` `055f5f38a`; all four evolve quickly):

| Capability | Witch Reader | CrossPoint (`develop`) | CrossInk (`development`) | Matcha Reader (`develop`) |
| --- | --- | --- | --- | --- |
| **Primary focus** | Full CSS layout, complex-script shaping, vertical CJK, C3+S3 parity | Broad board support, highlights/clippings, Readium LCP, plugins | Polished UI/UX, modular packs, refined everyday reading | Japanese & Chinese reading and language learning |
| **TrueType (`.ttf`/`.otf`) on C3 (X3 / X4)** | ✅ Flash glyph store + script-aware stem fitter (Latin, CJK, Arabic, Devanagari, Bengali, Myanmar) | ❌ `.cpfont` only (TTF + FreeType auto-hint on S3/PSRAM) | ❌ `.cpfont` only (TTF on S3/PSRAM) | ❌ `.cpfont` only (TTF on S3/PSRAM) |
| **Indic (10 scripts)** | ✅ OpenType `OtShaper`, 12 Indic syllable hyphenation packs, Indic inside RTL, shaped UI titles | ✅ OpenType `OtShaper` (`ComplexShaper` on TTF & `.cpfont` blobs); no Indic hyphenation | ✅ OpenType `OtShaper` (on `development`, not yet `main`) | ✅ OpenType `OtShaper` (inherited from CrossPoint) |
| **Burmese (Myanmar script)** | ✅ OpenType shaping (`OtMyanmar`, 18 languages) + syllable line breaks + stem fitter | ❌ Not shaped | ❌ Not shaped | ❌ Not shaped |
| **Arabic / Persian / Urdu** | ✅ HarfBuzz 14.5 GSUB/GPOS (all 3 Unicode blocks, language tags, tajweed spans, end-of-ayah/number signs, Arabic stem fitter, live-joined Arabic keyboard, Saturday week start) | ⚠️ Presentation forms only; unjoined keyboard entry | ⚠️ Presentation forms only (RTL + RTL clippings); no Arabic keyboard | ⚠️ Presentation forms only (CJK-focused) |
| **Hebrew, Jewish languages & mixed Bidi** | ✅ 99.9% book-line bidi, `<bdi>`/`<bdo>`/`unicode-bidi`, logical `ה׳` (`U+05F3`) across cantillation/spans, `he`/`iw`/`yi`/`lad`/`jrb`, RTL buttons/taps/bars | ⚠️ 52.6% book-line bidi; visual `'ה` (ASCII apostrophe); taps/swipes RTL only | ⚠️ CrossPoint bidi base + RTL clipping selection & gesture reversal | ⚠️ CrossPoint bidi base |
| **Vertical CJK (`vertical-rl`) & regional CJK** | ✅ Automatic & per-book, CLREQ/JLREQ/KLREQ punctuation, ruby, emphasis dots, `tate-chu-yoko`, vertical dict | ❌ Horizontal only | ❌ Horizontal only | ✅ Native tategaki, vertical punctuation/small kana, furigana scaling (40–70%) |
| **Multi-script dictionary page** | ✅ Auto script font switch, IPA merged into all 26 Noto script families, shaped HTML & plain-text definitions, niqqud/harakat/elision stripping, "Did you mean?", CJK longest-prefix | ⚠️ Reader font only; strips Hebrew/Arabic vowel marks; no plain-text shaping or IPA script families | ⚠️ Reader font only; strips Hebrew/Arabic vowel marks & French elisions; suggestions | ✅ Custom JP/ZH engine: word segmentation, Japanese deinflection, Yomitan/pitch accent, Anki mining |
| **Keyboards & folded search** | ✅ 11 layouts (incl. Greek, Hebrew, live-joined Arabic + RTL caret); accent/ligature/Greek-tonos-folded book search | ⚠️ 10 layouts (no Greek, no live-joined Arabic caret); no folded in-book search | ⚠️ 9 layouts (no Arabic or Greek) | ⚠️ 10 layouts (no Greek) |
| **CSS layout & extras** | ✅ Floating images, 8-col tables, Markdown, Publisher Fonts, Weather | ✅ Highlights/clippings, LCP loans, OPDS 2, on-device plugins | ✅ Polished UI, guide dots, inline images/tables, modular SD packs, `inky` web tool | ✅ Manga reader mode, embedded book fonts, separate Latin/CJK profiles, language-split stats |

**Which one should you pick?**
* Pick **Witch Reader** if you read Arabic/Persian/Urdu, Hebrew/Yiddish/Ladino, Indic languages, or Burmese, want **TrueType + OpenType shaping + vertical CJK + Publisher Fonts** working identically on an **X3/X4** (no PSRAM) as well as S3 boards, use bilingual multi-script StarDict dictionaries, or want floating images, 8-column tables, and Markdown.
* Pick **Matcha Reader** if your main goal is studying Japanese or Chinese — its Japanese deinflection, Yomitan/pitch-accent dictionaries, furigana sizing, Anki sentence mining, and manga mode are built specifically for that workflow.
* Pick **CrossInk** if visual polish and a streamlined, refined UI/UX are your top priority.
* Pick **CrossPoint** if you want highlights & clippings (`My Clippings.txt`), Readium LCP library loans, OPDS 2, on-device plugins, or boards Witch Reader does not support (such as M5Stack PaperMono or Metalio E-Ink 4).

For the full feature-by-feature and measured speed comparison with CrossPoint, see [Feature Comparison](./docs/feature-comparison.md).

### Supported Languages

Witch Reader renders text using the following Unicode character blocks, enabling support for a wide range of languages:

*   **Latin Script (Basic, Supplement, Extended-A):** Covers English, German, French, Spanish, Portuguese, Italian, Dutch, Swedish, Norwegian, Danish, Finnish, Polish, Czech, Hungarian, Romanian, Slovak, Slovenian, Turkish, and others.
*   **Cyrillic Script (Standard and Extended):** Covers Russian, Ukrainian, Belarusian, Bulgarian, Serbian, Macedonian, Kazakh, Kyrgyz, Mongolian, and others.
*   **Chinese, Japanese and Korean:** with your language's font from the **Font Manager**, lines break and punctuation is spaced by CJK rules, and a book can be set in vertical columns (**Vertical Text** in the **[Reader settings](#372-reader)**). What is left is listed under **[Current Limitations](#7-current-limitations--roadmap)**.
*   **Indic scripts (Devanagari, Bengali, Gurmukhi, Gujarati, Odia, Tamil, Telugu, Kannada, Malayalam, Sinhala):** Hindi, Marathi, Nepali, Sanskrit, Konkani, Maithili, Bhojpuri, Awadhi, Magahi, Rajasthani, Dogri, Bodo and Newari (Devanagari), Bengali, Assamese and Manipuri (Meitei, written in the Bengali script), Punjabi, Gujarati, Odia, Tamil, Telugu, Kannada, Malayalam and Sinhala are shaped with a TrueType family that maps their script: conjuncts are formed and vowel signs sit where the script puts them. The Font Manager offers a Noto Sans and a Noto Serif family for each script (NotoSansDevanagari, NotoSerifBengali and so on; Odia is NotoSansOriya and NotoSerifOriya), each with a Regular and a Bold file. A book in one of these languages uses an installed family of its script by itself when the reader font you chose has none of the script's letters: Noto Sans if your reader font's name contains "Sans", otherwise Noto Serif (so Inter or OpenDyslexic get Noto Serif first, and so does any built-in reader font, which counts as a serif one here), and the other one when only that is installed. You can also choose the family as the reader font. If no family of the script is installed, opening the book first offers to download one (see **[Reading fonts](#reading-fonts)**); without it, the book opens in your reader font and draws the script's letters as replacement boxes. A bitmap font that has the script's letters places their vowel signs but forms no conjuncts; the built-in fonts have none of these letters. With the language's **[hyphenation pack](#hyphenation-packs)** (Hindi, Marathi, Sanskrit, Bengali, Assamese, Punjabi, Gujarati, Odia, Tamil, Telugu, Kannada, Malayalam) a line may also end inside a word, between two syllables, without a hyphen. A chapter in these scripts takes longer to prepare the first time you open it: on the X3, a 2,593-word chapter of a Hindi novel takes 6.9 s, against 2.6 s for a Latin chapter of the same length. While you read, the next chapter is prepared in the background.
*   **Hebrew:** lines run right to left, with Latin words and numbers inside them left to right, and the niqqud (vowel points) sit on their letters. It needs a font that has the Hebrew letters, which the built-in fonts do not: the Font Manager offers **NotoSansHebrew** and **NotoSerifHebrew**, each with a Regular and a Bold file. A Hebrew, Yiddish or Ladino book uses an installed one by itself when the reader font you chose has no Hebrew letters: Noto Sans Hebrew if your reader font's name contains "Sans", otherwise Noto Serif Hebrew, and the other one when only that is installed. You can also choose the family as the reader font, or put another TrueType family's files in `/.crosspoint/fonts/<Family>/`.
*   **Arabic, Persian (Farsi) and Urdu:** lines run right to left, with Latin words and numbers inside them left to right, and the letters are joined into words, with their vowel marks placed; the end-of-ayah sign (۝) and the other number signs are drawn around the digits after them, as a Quran shows its verse numbers. This needs a TrueType family that has the Arabic letters: the Font Manager offers **NotoNaskhArabic** (a serif, Naskh) and **NotoSansArabic**, each with a Regular and a Bold file. A book in an Arabic-script language (also Pashto, Sindhi, Uyghur, Sorani Kurdish and the like) uses an installed one by itself when the reader font you chose has no Arabic letters: Noto Sans Arabic if your reader font's name contains "Sans", otherwise Noto Naskh Arabic, and the other one when only that is installed. You can also choose the family as the reader font. If neither is installed, opening the book first offers to download one (see **[Reading fonts](#reading-fonts)**); without it, the book opens in your reader font: a TrueType reader font that has the Arabic letters joins them, one without them draws replacement boxes, and a bitmap or built-in font never joins. A chapter in these languages takes longer to prepare the first time you open it: on the X3, a 2,529-word chapter of an Arabic book takes 7.9 s, against 2.5 s for a Latin chapter of the same length. While you read, the next chapter is prepared in the background.
*   **Myanmar (Burmese, Mon, Shan, S'gaw Karen and the other languages of the script):** shaped with a TrueType family that has the Myanmar letters: the vowel sign ေ and the medial ြ are drawn before their consonant, stacked consonants and kinzi take the font's forms, and the marks sit where the font puts them. The Font Manager offers **NotoSansMyanmar** and **NotoSerifMyanmar**, each with a Regular and a Bold file; their lines are taller than a Latin font's, for the stacks and the marks below, so a page holds fewer of them. A book in a Myanmar-script language uses an installed one by itself when the reader font you chose has no Myanmar letters: Noto Sans Myanmar if your reader font's name contains "Sans", otherwise Noto Serif Myanmar, and the other one when only that is installed. You can also choose the family as the reader font. A bitmap or built-in font does not shape Myanmar. Burmese puts spaces between phrases, not words, so a line may also end inside a phrase, between two syllables, without a hyphen and whatever the **Hyphenation** setting: never inside a syllable, a stacked consonant or kinzi, never inside a number, and never before ၊ or ။. A justified line stretches only the spaces between phrases. Latin words in such a paragraph are hyphenated only with **Hyphenation** on. The text must be Unicode: a book in the older Zawgyi encoding shows its letters in the wrong order and with dotted circles, and the reader neither detects nor converts it, so convert such a book to Unicode on a computer before you transfer it.

*   **Vietnamese:** the built-in reading fonts have its precomposed letters with their tone marks.
*   **Greek:** needs a TrueType or OpenType reading font that has the Greek letters; the built-in reading fonts have none. The menu fonts and the keyboard have Greek. With the **[hyphenation pack](#hyphenation-packs)** for Greek, books in modern spelling and in the old one with breathings and several accents (polytonic) are hyphenated; a book marked as Ancient Greek (`grc`) is not.

### Language packs

Some language support is not built into the firmware but downloaded from the **Font Manager** (Settings → Reader), so
the firmware keeps its room for everything else. A pack you do not install costs nothing.

#### Interface languages

* **English** is built in. Every other interface language is a pack of its own, its menus and messages
  (**Language-German** and so on in the Font Manager, 10–15 KB each).
* **Getting a pack.** Picking a language under **Language** (Settings → System) whose pack is not on the card asks
  whether to download it, in one question with the language's hyphenation pack (or, for Chinese, Japanese and Korean, its
  interface pack) when that is missing too. **Download** connects to Wi-Fi and installs it in the Font Manager; leaving
  the Font Manager puts the new language in use (on the X3 and X4 through a quick restart). Until the pack is there, the interface stays in English.
  The Home screen asks once after a start when the card lacks the pack of the language you set; **No** is remembered
  there, and picking the language again asks again.
* **Without Wi-Fi**, copy the pack to `/.crosspoint/lang/` on the card and restart: `de.cplang` for German, as named in
  the `Language-<Name>` folders of the firmware's repository (`assets/sd-fonts/Language-German/de.cplang`).
* A pack serves every firmware from 2.41 on. After an update the reader rebuilds the language from the pack on the card
  once, about a second, without a download.
* **X4 Pro installed over its stock firmware.** The reader keeps the interface language (and its font cache) in a
  flash area, a `spiffs` partition of its partition table. An SD card, OTA or web-flasher install keeps the table the
  device came with, whose `spiffs` partition is too small for it (80 KB on the X4 Pro's factory layout, against the
  128 KB the language takes since 2.41) or missing. The X4 Pro, T5 S3, Murphy M3 and BOOX Picco (on Onyx's table, whose
  `spiffs` partition is left to Onyx's data) then keep the area in their PSRAM
  and save it to the card as `/.crosspoint/flash-area.img` (3.4 MB) before sleeping or restarting, and when a book
  closes. Everything works; the first start writes the file once (a few seconds), and the first book after a start
  reads its TrueType font back from the card. Deleting the file only costs that rebuild. **System
  Information** shows it in its Flash section: **Flash area** reads "PSRAM + card", with "spiffs 80.0 KB" (or
  "spiffs -") below it.
* **Updating from 2.40 or 2.41RC** keeps your interface language without a download: on the first start the reader writes
  the language it kept in its memory to the card as its pack. Chinese, Japanese and Korean, which only 2.41RC had, are
  downloaded once.
* **Removing a pack** in the Font Manager, or with **Delete** under Language packs in the web interface's Font Manager, makes the interface English from the next start.

#### Hyphenation packs

* **English** is hyphenated out of the box. **German, French, Spanish, Italian, Portuguese, Polish, Swedish, Russian,
  Ukrainian, Dutch, Czech, Danish, Slovenian, Lithuanian, Catalan, Belarusian, Finnish, Turkish, Hungarian, Greek,
  Hindi, Marathi, Sanskrit, Bengali, Assamese, Punjabi, Gujarati, Odia, Tamil, Telugu, Kannada and Malayalam** each hyphenate
  with their pack (0.2–206 KB). A book in a language without its pack is laid out without hyphenation, as is a language not
  listed here.
* The reader picks the pack by the book's language, as the book's metadata names it.
* **Getting a pack.** With **Hyphenation** on:
  * Opening a book whose language has a pack that is not on the card asks, before the first page, whether to download
    it, in the same question as the book's [reading font](#reading-fonts) when that is missing too. **Download**
    connects to Wi-Fi and installs it in the Font Manager; leaving the Font Manager brings you back to the book, now
    hyphenated. **No** is remembered for that language, for every book.
  * The Home screen asks once after a start for the interface language's pack, when the card lacks it.
  * The Font Manager lists every pack as a row at the end of its list, named after its language (**Hyphenation-German**
    and so on), whether or not you were asked. **Download All** leaves them out.
  * Packs that CrossInk put in `/.crossink/hyphenation/` are used as they are. A pack copied by hand goes to
    `/.crosspoint/hyphenation/`, named `hyph-<code>.cphyph` (`hyph-de.cphyph`).
* **On the X3 and X4** a pack is copied into the reader's flash memory: when the Font Manager installs it, or at the first
  book that needs it ("Preparing hyphenation...", about a second for German, once). When the
  partition table leaves no room for it ([emergency mode](#8-troubleshooting-issues--escaping-bootloop)), it is read from
  the card while the book is laid out, which makes a chapter slower to prepare. The other devices read it
  into memory when the book opens.
* **Indic languages** break a line between two syllables of a word, without a hyphen.
* **Removing a pack** in the Font Manager, or with **Delete** under Language packs in the web interface's Font Manager, stops hyphenating that language's books.
* **Updating from 2.40 or earlier**, which had German, French, Spanish, Italian, Portuguese, Polish, Swedish, Russian and
  Ukrainian built in: their books are laid out once more, and are hyphenated again once their pack is installed.

#### Reading fonts

* A book in Chinese, Japanese, Korean, an Indic language, Arabic, Persian, Urdu, Hebrew or Myanmar needs a font of its
  script. When the reader font you chose has none of its letters, the book uses an installed Noto family of the script
  by itself (see **[Supported Languages](#supported-languages)**).
* **When none is installed**, opening the book asks, before the first page, whether to download the one it would use
  first: Noto Sans when your reader font's name contains "Sans", otherwise Noto Serif (NotoSerifDevanagari for a Hindi
  book in Serif, NotoNaskhArabic for an Arabic one). These families take 0.2–7.3 MB of the card. When the book's
  [hyphenation pack](#hyphenation-packs) is missing as well, the same question offers both. **Download** connects to
  Wi-Fi and installs it in the Font Manager; leaving the Font Manager brings you back to the book, now drawn in it.
  **No** is remembered for that script, for every book and both styles; the Font Manager still has the families.
* Not asked when you chose a font for the book itself, or when the book's own fonts
  (**[Publisher Fonts](#372-reader)**) have its letters.

#### Interface packs

The menu fonts hold Latin, Cyrillic, Greek, Hebrew and Arabic letters. Arabic, Persian and Urdu titles, authors and
chapter names are joined and run right to left in every menu font, with no download: vowel marks are centred over their
letter, and lam-alef is the only ligature. For book titles, authors and chapter names in other scripts, on the screens
outside a book, the Font Manager offers interface packs. They install like a font, are not offered as reading fonts,
and are left out of **Download All**.

* **ChineseUI, ChineseTradUI, JapaneseUI, KoreanUI** (1.5–3.3 MB each): CJK titles are drawn whole instead of with boxes
  for the characters the menu fonts lack. A title with Japanese kana takes the Japanese pack first and one with Hangul
  the Korean one; any other takes the interface language's region first, then Simplified Chinese, Traditional Chinese,
  Japanese and Korean, so one title keeps one region's character forms. Inside a book, the book's own font draws them.
* Indic and Myanmar titles have no interface pack yet: see **[Current Limitations](#7-current-limitations--roadmap)**.

---

## 5. Touch Controls

*Applies to the touch devices only — the **LilyGo T5 S3 Pro**, the **Xteink X4 Pro**, the **Murphy M3**, the **BOOX Picco** and the **EEGO A4**.
The X3, X4 and X4 Classic have no digitiser, nothing in this section appears in their Settings, and
the code behind it is not even built into their firmware.*

Touch is an addition to the buttons, never a replacement: every button still does exactly
what it did, and everything described here can be switched off.

Two things are worth knowing before the tables:

- **What each zone does is a setting; where the zones are is not.** Every gesture below
  can be reassigned under **Settings → Controls → Gesture actions**, using the same list
  of actions a physical button offers.
- **The device can show you its own answer.** **Settings → Controls → Gesture overview**
  draws the zones with *your* current assignments in them. It is generated from your live
  settings, so it is right even when this page is out of date — trust it over this text.

### 5.1 The two master switches

Both live under **[Settings → Controls](#373-controls)**, beside **Touch Lock**, which turns all touch off, books
included (see **[5.8](#58-turning-it-off)**):

| Setting | Governs | Default |
| --- | --- | --- |
| **Touch Navigation** | Everything **outside** a book: list rows, book covers, the home menu, the settings tabs, the on-screen button hints, the edge gestures | On |
| **Touch Page Turn** | The **reading page** itself: how touch turns pages | Tap Zones |

They are separate on purpose. Turning off page-turn taps so a resting thumb cannot flip a
page should not also stop you tapping a book in the library, and vice versa.

Neither can strand you:

- With **Touch Page Turn** off, the reader bars (and through them the reader menu) are still
  reachable — by the swipe up from the bottom edge, by the centre tap, by a tap on the status
  bar, and by the Confirm button.
- With **Touch Navigation** off, the menus are button-only. On the **X4 Pro**, **LilyGo T5 S3** and
  **EEGO A4**, Back and Confirm come from the capacitive Home key, which the firmware feeds in as *button*
  presses below the level this setting acts on. On the **Murphy M3** (Confirm / double-press
  Confirm) and **BOOX Picco** (Power / double-press Power), those physical buttons serve as
  Confirm and Back by default (and can be amended individually under **Settings → Controls → Button Actions**).

| Controls (touch settings) | Gesture actions |
| --- | --- |
| <img src="docs/images/touch/touch-settings.png" width="220" alt="Settings → Controls on a BOOX Picco showing Touch Lock, Touch Navigation, Tap Action, Touch Page Turn, Slide Switch, Gesture actions, Tilt Page Turn, Button Actions Overview and Gesture overview."> | <img src="docs/images/touch/gesture-actions.png" width="220" alt="Settings → Controls → Gesture actions on a BOOX Picco listing Swipe, Tap and Long tap gestures with their assigned actions."> |

### 5.2 Menus, lists and everything outside a book

Outside a book, **taps belong to whatever is on screen** — a row, a cover, a keyboard key,
a button hint. Only swipes and corner holds are treated as gestures there.

**One tap opens a row.** A tap on a list row opens it, as on a phone. If you would rather
a mis-tap cost one more tap than an action to undo, set **Settings → Controls → Tap Action**
to *Select, then activate*: the first tap then *moves the highlight* to the row and stops,
and a second tap on the highlighted row opens it. A reader set up before 2.55 keeps the
choice it had saved.

**Tabs are a single tap.** Tapping Display / Reader / Controls / System in Settings,
Navigation / Settings / Sync / Tools in the reader menu, or Books / Recent / New / Authors in
the Library, switches category immediately —
you can already see which tab you are choosing, so there is nothing to confirm.

**The button hints are tappable.** The labelled boxes along the bottom edge, and the side
hints, do exactly what the physical button under each label does — including any remapping
you have configured. *Holding* a hint is the same as holding that button.

**Exit buttons.** File Transfer, its hotspot, Calibre Wireless and USB Drive (while it waits for
a computer) also show an **Exit** button below their status on a touch screen. It does what
**Back** does.

| Gesture | What it does |
| --- | --- |
| Tap a row, cover, folder or button hint | Open it (with *Select, then activate*: select it; tap again to open it) |
| Hold a button hint | The same as holding that button |
| Swipe up / down over a list | Page the list (on both Bookmarks lists and Wi-Fi networks, a swipe does nothing for now) |
| Swipe **right from the left edge** | Back |
| Swipe **down from the top edge** | Reading light panel |
| **Hold the top-left corner** | Toggle the reading light — the same as in a book |

> The LilyGo T5 S3 has a **Down** key but no **Up** key, so paging a list *backward* has no
> physical button there — a swipe is how you do it, or, on the lists that follow
> [Moving through lists](#moving-through-lists), holding the **«** hint box. Swipes work on the
> X4 Pro as well, which has both keys.

### 5.3 The reading page: taps and holds

The page is divided into three columns. The outer columns turn pages over their whole
height; the middle column is split into three.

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
| Hold left / right column | Previous / Next chapter |
| Hold centre | Look the word up in the dictionary |
| Hold bottom | Bookmark this page, or remove its bookmark |
| Hold top | *(nothing)* |

**Touch Page Turn** decides what the two outer columns do (in a book whose pages turn right to left, the outer columns swap: the left one shows the next page and the right one the previous):

| Mode | What the page does |
| --- | --- |
| **Tap Zones** *(default)* | Tap the left third for the previous page, the right third for the next |
| **Tap Zones (Inverted)** | The same, mirrored |
| **Swipe** | Horizontal swipes turn pages; the taps stay free |
| **Tap Zones + Swipe** | Both: the outer-third taps and horizontal swipes turn pages, one page per touch |
| **Off** | The page ignores touch for page turns |

A tap on the status bar, at the top or the bottom of the page wherever it is shown, opens the reader bars
even in the two outer columns: the band from the screen edge to the text (at least about a fingertip tall)
belongs to the status bar, and the columns turn pages everywhere else.

| Tap / hold zones (`Gesture overview`, 1 / 3) | Reading page (tap the status bar) | Reader bars opened (with light icon) |
| --- | --- | --- |
| <img src="docs/images/touch/gesture-overview-taps.png" width="200" alt="Gesture overview page 1 of 3 on a BOOX Picco: Tap / hold zones showing the three columns, middle top/centre/bottom cells and four corner squares with bold tap labels and hold labels underneath."> | <img src="docs/images/touch/status-bar-page.png" width="200" alt="A reading page of Moby-Dick on a BOOX Picco with the status bar along the bottom edge showing battery, chapter title, page count and percentage."> | <img src="docs/images/touch/status-bar-bars.png" width="200" alt="The reader bars opened over Moby-Dick on a BOOX Picco after tapping the status bar: top bar with back arrow, book title, reading light sun icon and bookmark star; bottom bar with the five tab icons."> |

The centre tap for the reader bars has no switch of its own. To turn it off, bind
**Tap centre** to *Ignore (do nothing)* in *Gesture actions* — the bottom-edge swipe and
the Confirm button still reach the bars.

### 5.4 The reading page: swipes

**A vertical swipe is decided by where your finger starts, not where it ends.** Put your
finger on the control you want, then move; you never have to judge distance. A swipe needs
about 60 px of travel to count as a swipe rather than a tap.

```
 +---------------------------------+
 |    top edge: reading light      |
 +-----+---------------------+-----+
 |     |                     |     |
 |Bright|   < 10 pages >     |Warmth|
 | ness |                    |      |
 |     |                     |     |
 +-----+---------------------+-----+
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

The left and right edge columns stop short of the top and bottom bands, so a swipe starting
in a corner cannot mean two things at once. A vertical swipe down the **middle** of the page
does nothing on purpose — it stops a thumb resting mid-page from dimming the screen.

The ten-page skips read as one rule with the taps beside them: the left column already means
*back*, so a tap there goes back one page and a sideways flick in either direction inside that
column goes back ten (matching **Swipe sideways, left zone** and **Swipe sideways, right zone**).
Every gesture above is the default and can be amended individually under **Settings → Controls → Gesture actions**.

<img src="docs/images/touch/gesture-overview-swipes.png" width="220" alt="Gesture overview page 2 of 3 on a BOOX Picco: Swipe zones showing Reading Light along the top edge, Reader Bars along the bottom edge, Light Brighter/Dimmer and Skip 10 on the left edge, Light Warmer/Cooler and Skip 10 on the right edge, and Nothing in the centre.">

### 5.5 Corners, and two fingers

**The four corners answer only to a hold, never a tap**, so adding them changed the meaning
of no tap anywhere. Each corner is one eighth of the screen's *shorter* side, which keeps it
square and the same physical size whichever way you hold the device.

| Gesture | Default |
| --- | --- |
| **Hold the top-left corner** | **Toggle the reading light** |
| Hold the other three corners | *(nothing — free for you to assign)* |

The top-left corner hold works on **every screen**, not just while reading. One gesture, one
meaning, wherever you are — a reader should not have to know which screen they are on to turn
the light off.

> The reading light is the one control the brightness swipes cannot reach: swiping down only
> dims to a minimum, and swiping up on a dark screen turns the light *on*. Turning it **off**
> needs its own gesture, and a corner hold is deliberate enough not to fire while you shift
> your grip.

**Double-press the Power button** for the same thing without touching the screen at all
(the default on the X4 Pro, LilyGo T5 S3 and EEGO A4). Sleeping requires **holding** Power: by default,
a single short press is ignored on the X4 Pro, LilyGo T5 S3 and EEGO A4, and acts as Confirm on the
BOOX Picco (where double-press Power is Back and the slide switch toggles the light). On the
Murphy M3 there is no separate Power key and holding Confirm sleeps by default. All Power and
Confirm actions are defaults and can be amended individually under **Settings → Controls → Button Actions**.
This is the route to reach for in the dark: no overlay can cover a physical button.

Two-finger gestures work on the devices whose touch controller reports more than one finger:
the X4 Pro, the T5 S3, the BOOX Picco and the EEGO A4.

| Gesture | Default |
| --- | --- |
| Pinch in / out | Smaller / Larger text |
| Rotate clockwise / anticlockwise | Change orientation forward / back |

Turning two fingers back the way they came undoes the rotation rather than advancing three
more steps.

<img src="docs/images/touch/gesture-overview-two-fingers.png" width="220" alt="Gesture overview page 3 of 3 on a BOOX Picco: Two fingers showing Pinch in (Smaller Text), Pinch out (Larger Text), Rotate clockwise (Change Orientation) and Rotate counterclockwise (Change Orientation Back).">

### 5.6 Reading light

*Devices with a frontlight or backlight only.*

Under **Settings → Display → Reading light**:

- **Reading Light** — on / off
- **Brightness** — 1–100%. The scale is perceptual, so the low end has as many usable steps
  as the top; there is deliberately no 0%, because that is what the on/off switch is for
- **Warmth** — 0 (fully cool) to 100 (fully warm). Only on a device with a second warm
  channel. Brightness is the *total* light and warmth splits it between the two LED strings,
  so changing it shifts the colour without changing how bright the page looks
- **Restore Light on Wake** — whether waking brings the light back. Brightness and warmth are
  always remembered; this only controls the on/off state

Both sliders **preview as you move them**, so you can judge the level by looking at the page
rather than at a number. Cancel puts back what you had. If the light was off when you opened
the slider, previewing lights it and both Cancel *and* Confirm put it back off — asking for a
brightness is not asking for the light to come on.

The quickest routes to it without opening Settings:

- **Swipe down from the top edge** for the light panel, on any screen. Its **Dark Mode** switch
  turns Dark Mode on or off in one tap; the panel closes and the screen comes back in the other
  colours. Under **Scheduled** it holds until the dark hours next start or end
- **Hold the top-left corner**, or **double-press Power** (on the BOOX Picco: the slide switch), to toggle it
- **Swipe up / down at the left edge** to brighten and dim, and at the right edge for warmth

<img src="docs/images/touch/light-panel.png" width="240" alt="The Reading light drawer pulled down from the top edge over Moby-Dick on a BOOX Picco: Brightness slider at 78% with minus, plus and sun on/off buttons; Warmth slider at 50% with minus, plus and crescent-moon Dark Mode toggle; drag handle above the book page.">

Adjusting brightness while the light is off turns it on — a brightness gesture always means
"I want light". These all work on the home screen and in menus as well as in the reader, so
you can find a book in the dark.

The same actions are bindable to any button or gesture: **Toggle Reading Light**, **Light
Brighter**, **Light Dimmer**, **Open Light Panel**, and on a warm/cool device **Light Warmer** and
**Light Cooler**. The light panel also works from the keys, with touch off or locked: **Back** closes
it, **Confirm** switches the light, and **Up** / **Down** brighten and dim it in 5% steps (hold to keep
going). The LilyGo T5 S3 has no Up key, so there the keys only dim it. Warmth is set by touch.

### 5.7 Per-device differences

| | X4 Pro | LilyGo T5 S3 | Murphy M3 | BOOX Picco | EEGO A4 |
| --- | --- | --- | --- | --- | --- |
| Physical keys | Up, Down, Power | Down, Power | Confirm, Up, Down | Up, Down, Power, slide switch | Up, Down, Power |
| Back / Confirm | Home key: hold / tap | Home key: hold / tap | Confirm key: press twice / press | Power: press twice / press | Home key: hold / tap |
| Top edge, swipe down | Reading light | Reading light | Reading light | Reading light | Reading light, on units that have one |
| Bottom edge, swipe up | Reader bars | Reader bars | Reader bars | Reader bars | Reader bars |
| Right edge, swipe up/down | Light warmer / cooler | *(free — single-channel light)* | *(free — single-channel light)* | Light warmer / cooler | Light warmer / cooler |
| Two-finger gestures | Yes | Yes | No | Yes | Yes |

On a touch device **without** a reading light the two vertical edges swap roles: the top edge
becomes the reader bars, there being no light panel to put there, and the bottom edge returns
Home.

### 5.8 Turning it off

- **Settings → Controls → Touch Lock** → *On* turns touch off everywhere, the reading page included:
  read by the keys alone. Bind **Toggle Touch Lock** to a key to switch it with one press (not to a gesture:
  no gesture reaches the device while it is on), or on the BOOX Picco set the slide switch to "Touch". On the
  BOOX Picco it stays off unless a key can still switch it off: a key bound to **Confirm** (a press of Power, unless
  you changed it) or to **Toggle Touch Lock**, or the slide switch set to "Touch".
- **Settings → Controls → Touch Page Turn** → *Off* stops touch turning pages, and nothing
  else.
- **Settings → Controls → Touch Navigation** → *Off* silences touch outside the reading page,
  the reader menu, table of contents and dictionary included. The light panel pulled down over
  the page is part of it and keeps touch.
- **Settings → Controls → Tap Action** switches list rows between select-then-open and
  open-on-first-tap.
- Any single gesture can be set to **Ignore (do nothing)** in *Gesture actions* to switch just
  that one off. This is different from **Built-in**, which means "leave this to the screen" —
  each row names what Built-in will actually do, so "Swipe left" reads *Next Page* while you
  are in Swipe mode and *Nothing* when you are not.
- The action **Toggle Touch Navigation** can be bound to a button, if you want to silence
  touch outside books without going into Settings.

### 5.9 If a gesture does nothing

1. Open **Settings → Controls → Gesture overview** and check what that zone is actually
   assigned to. A gesture showing *Built-in* does whatever the reader would have done anyway,
   which for most zones is nothing.
2. A vertical swipe must **start** in the edge column or band it belongs to. Starting
   mid-page is unassigned by design.
3. A swipe needs about 60 px of travel to register as a swipe rather than a tap.
4. Light and warmth actions do not appear on a device without that hardware, and two-finger
   actions do not appear on a controller that reports a single finger. The overview page only
   ever shows what your device can do.
5. Corner zones answer to a **hold**, not a tap.

For the developer-facing account of how this was built and why each default was chosen, see
[`docs/touch-gestures.md`](docs/touch-gestures.md) and
[`docs/contributing/touch-architecture.md`](docs/contributing/touch-architecture.md).

---

## 6. Chapter Selection Screen

Accessible by pressing **Confirm** while inside a book and selecting **Select Chapter**.

The list opens on the chapter you are reading. Sections are indented under their chapter, and a long
title wraps onto a second line, keeping its indent; only a title too long for two lines ends in "…".

1.  In an EPUB, move through the list as **[Moving through lists](#moving-through-lists)** describes:
    **Up / Down** step one entry, hold **Left / Right** to page. XTC and Markdown books still step with
    **Up / Down** and page with a short **Left / Right**.
2.  Press **Confirm** to jump to that chapter or section.
3.  *Alternatively, press **Back** to cancel and return to your current page.*

<img src="docs/images/reader/toc.png" width="240" alt="The Select Chapter screen on an Xteink X3 for Pride and Prejudice: long chapter titles wrapped onto two lines, the current chapter highlighted, a scrollbar on the right, and Up, Down and Back/Select/Up/Down button hints.">

---

## 7. Current Limitations & Roadmap

Please note that this firmware is currently in active development. The following features have known limitations:

* **Cover Images:** Large cover images embedded into EPUB require several seconds (~10s for ~2000 pixel tall image) to convert for the sleep screen and home screen thumbnail. Uploading the book with **Optimize EPUB** in the web interface's File Manager, or optimizing it there afterwards, resizes them and speeds this up (see [Optimizing EPUBs](./docs/webserver.md#optimizing-epubs)).
* **Right-to-left scripts (Hebrew, Arabic, Farsi, Urdu):** lines run right to left, and so do a book's pages (see **[Books that turn right to left](#books-that-turn-right-to-left)**). In a book, Arabic-script letters are joined only in a TrueType family that has them (see **[Supported Languages](#supported-languages)**). Outside a book, titles are joined by the menu fonts' Arabic: lam-alef is their only ligature, and vowel marks are centred over their letter.
* **CJK (Chinese, Japanese, Korean):** books break lines and space punctuation by CJK rules; install your language's font from the **Font Manager**. Installing the **ChineseUI**, **ChineseTradUI**, **JapaneseUI** or **KoreanUI** interface pack from the Font Manager draws CJK book titles, authors and chapter names outside a book (without them, characters the menu fonts lack show as boxes). There is still no CJK keyboard. Vertical text has the limits listed under **Vertical Text** in the **[Reader settings](#372-reader)**.
* **Indic scripts (Hindi, Bengali, Tamil, Malayalam and the others under [Supported Languages](#supported-languages)) and Burmese:** the menu fonts have no Indic or Burmese letters. Book titles, chapter names and the TOC in an Indic script or Burmese are drawn in the reader's font (in the reader, the book's own; on the Library, Home and the other screens that list books, the font of the last book you opened) and shaped there, conjuncts and all, when that font has the script; a title in a script that font lacks is left out, so a Tamil title shows after you read a Tamil book, not after a Hindi one. A font that cannot be shaped (a bitmap font) places the vowel signs but draws a conjunct with a visible virama. A Hebrew or Arabic title reads right to left.
* **Maths and arrows in the built-in fonts:** Serif and Noto Sans have no maths operators or arrows (∀ ∃ ∈ ∩ ∪ ⇒ ↔ and the like) and draw a box for them. A book that needs them reads well in any full TrueType or OpenType font from the **Font Manager** or the card.
* **Hyphenation:** Romanian and Kazakh have no hyphenation patterns to make a **[hyphenation pack](#hyphenation-packs)** from. Books marked as Ancient Greek (`grc`) are not hyphenated. Hungarian's pack is built from an older, smaller set of patterns (2003): about 4 words in 100 break differently than with the current set.

---

## 8. Troubleshooting Issues & Escaping Bootloop

If an issue or crash is encountered while using Witch Reader, feel free to raise an issue ticket and attach the serial monitor logs. The logs can be obtained by connecting the device to a computer and starting a serial monitor. Either [Serial Monitor](https://www.serialmonitor.org/) or the following command can be used:

```
pio device monitor
```

If the device is stuck in a bootloop, press and release the Reset button. Then, press and hold on to the configured Back button and the Power Button to boot to the Home Screen.

**Recovery Firmware Mode:** Hold **Up + Power** while booting (or **Down + Power** on boards where **Up** is a boot strap pin) to boot straight into **SD Card Firmware Update** and flash a firmware `.bin` file from the SD card. (Requires a dual-slot partition table; not available on a BOOX Picco still running Onyx's single-slot stock partition table.)

**After a crash** the reader writes `/crash_report.txt` at the top of the SD card when it starts again: the firmware version, what went wrong, the last lines of the log and the stack. Attach it to the issue. A restart by the watchdog writes one only when the reader caught the crash first, so a report is not replaced by an empty one. The file is a `.txt`, so the Library's Books tab and **All Files** list it, but it does not appear in Recent, New or Authors (see **[Recent, New and Authors](#34-recent-new-and-authors)**).

**The interface is in English after an update or on another card:** every interface language but English reads its pack from the card (`/.crosspoint/lang/`). Pick your language again under **Language** (Settings → System) to download it, or copy it there by hand (see **[Interface languages](#interface-languages)**). If the pack is there and the interface stays English, look at **System Information**, in its Flash section: **Language** shows the language's code and, when its pack is not in use, why (`no pack`, `bad pack`, `no flash area`, `area too small`, `build`, `mmap`, `CRC`; `card` means it is in use, read from the card in emergency mode), and **Flash area** where the reader keeps it ("spiffs 3.4 MB" as flashed by us; "PSRAM + card" or "-" when the partition table has no room for it, with the table's `spiffs` partition on the line below; see the X4 Pro note under **[Interface languages](#interface-languages)**). Please quote both rows in a report; the serial log names the same in lines starting `[FLA]`, `[FLP]` and `[I18N]`.

**"Emergency mode" on the way to Home (X3, X4):** the device kept the partition table of the firmware it had before (an install over its original firmware, or an SD card or OTA update from another firmware), and that table has no `spiffs` partition for Witch Reader's flash area, or a smaller one than ours (3.4 MB; the X3's original table has 1 MB). The reader keeps its fonts, the interface language and hyphenation patterns there. It still works: where the area has no room for the interface language or the hyphenation patterns, they are read from the SD card instead (System Information's **Language** row then reads, for German, `DE: card`), and a chapter in a hyphenated language takes longer to prepare (about two to three times as long for German on an X3). TrueType fonts may not load. We strongly recommend a **Full install** with the [Witch Reader flasher](https://jpirnay.github.io/witchhunt-reader/): it writes our partition table, and the SD card keeps everything. A device that cannot be flashed over USB keeps working as it is. The notice is shown once per layout; **System Information** shows "Emergency mode" in its Flash section until the table is ours. The X4 Pro, T5 S3, Murphy M3 and BOOX Picco keep the area in their PSRAM instead (see **[Language packs](#language-packs)**) and never run in emergency mode.

**Books are no longer hyphenated after an update:** every language but English now hyphenates with a downloadable pack. With **Hyphenation** on, opening such a book offers its pack; if you answered **No**, install it from its row in the Font Manager (**Hyphenation-German** and so on) (see **[Hyphenation packs](#hyphenation-packs)**).

**A picture in a book still looks as it did before an update:** the reader keeps the pictures it has drawn in the book's cache and does not draw them again when an update changes how pictures are drawn. Open the book's menu in the library (hold **Right**, or touch the book and hold on a touch screen) and choose **Delete Book Cache**; the book then draws its pictures again. **Clear Reading Cache** under **[System](#374-system)** does it for every book.

There can be issues with broken cache or config. In this case, delete the `.crosspoint` directory on your SD card (or consider deleting only `settings.json`, `state.json`, or `epub_*` cache directories in the `.crosspoint/` folder).
