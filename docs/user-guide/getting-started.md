[← User Guide](../../USER_GUIDE.md) · **Getting Started** | [Home & Library](home-and-library.md) | [Reading](reading.md) | [Controls & Touch](controls-and-touch.md) | [Transfer & Sync](transfer-and-sync.md) | [Languages & Fonts](languages-and-fonts.md) | [Settings](settings.md) | [Troubleshooting](troubleshooting-and-limitations.md)

# Getting Started & Devices

New to Witch Reader? This page covers your first book, power and screenshots, the physical buttons on every supported device, and how lists and confirmation dialogs work across the firmware. For flashing instructions, see [Installation](../../README.md#installation).

## On this page

- [Quick Start](#quick-start)
- [Power, Startup & Screenshots](#power-startup--screenshots)
  - [Power On / Off](#power-on--off)
  - [First Launch](#first-launch)
  - [Taking a Screenshot](#taking-a-screenshot)
- [Supported Devices & Button Layouts](#supported-devices--button-layouts)
  - [Device Summary](#device-summary)
  - [Xteink X3 and X4](#xteink-x3-and-x4)
  - [Xteink X4 Pro](#xteink-x4-pro)
  - [Xteink X4 Classic](#xteink-x4-classic)
  - [LilyGo T5 S3 Pro](#lilygo-t5-s3-pro)
  - [Murphy M3](#murphy-m3)
  - [BOOX Picco](#boox-picco)
  - [EEGO Reader A4](#eego-reader-a4)
  - [Experimental Boards](#experimental-boards)
  - [On a Touch Screen](#on-a-touch-screen)
- [Moving Through Lists](#moving-through-lists)
- [Confirmation Dialogs (Questions)](#confirmation-dialogs-questions)

---

## Quick Start

These are the steps to your first book, and what the keys do on your device:

1. **Add books.** Copy them to the SD card, in any folder. Later you can also send them over Wi-Fi or USB with **[File Transfer](transfer-and-sync.md)**.
2. **Turn the device on** with the key listed for your device below. The **[Home](home-and-library.md#home-screen)** screen opens.
3. **Open a book.** Choose **[Library](home-and-library.md#library-screen)**, move to a book, and open it.
4. **Read.** Turn the pages. Press **Confirm** (or tap the middle of the page or the status bar) for the **[reader bars](reading.md#reader-bars)**: the table of contents and bookmarks, where you are in the book, the layout, the orientation, and **More** for the reader menu with every other per-book setting.
5. **Leave the book** with **Back**. Your place is saved.
6. **Put the device to sleep** with the same key that turned it on. If you forget, it sleeps by itself after 10 minutes.

The labels along the bottom of the screen always show what each button does at that moment. To change what a button does, see **[Buttons, Touch, Remotes & Reading Light](controls-and-touch.md)**.

In the tables below, **hold** means about a second, and a little less for Power and the Home key.

---

## Power, Startup & Screenshots

### Power On / Off

To turn the device on or off, **press and hold the Power button for approximately half a second** (the default behaviour). It wakes the way it is put to sleep, so with the defaults a tap leaves it asleep. Power's short and double press — for example, setting Short Press to **Sleep** so a brief tap puts the device to sleep and wakes it on ESP32-S3 boards and on the X4 with **Use Clock** on (the X3 and an X4 with **Use Clock** off still need a slightly longer press on battery to latch power) — as well as every other button's actions, can be amended individually under **Settings → Controls → Button Actions** (see **[Button Actions](controls-and-touch.md#button-actions)**).

The **Murphy M3** has no separate Power key: by default, hold **Confirm** for about a second to sleep and for about half a second to wake (Confirm's actions can likewise be amended individually under **Settings → Controls → Button Actions**).

To reboot the device (for example after a firmware update or if it's frozen), press and release the Reset button, and then quickly press and hold the Power button for a few seconds.

While the device charges, a bolt shows beside the battery level, and the Battery row in **System Information** reads, for example, *80% (Charging)*.

### First Launch

Upon turning the device on for the first time, you will be placed on the **[Home](home-and-library.md#home-screen)** screen.

> [!NOTE]
> On subsequent restarts, the firmware will automatically reopen the last book you were reading.

### Taking a Screenshot

When the **Power** button and **Down** button are pressed at the same time, the device takes a screenshot and saves it in the folder `screenshots/`. A screenshot taken in a book goes into a folder named after the book, and its name says where in the book it was taken: `screenshots/<title>/<title>_ch5_p42_4pct_<number>.bmp` (an EPUB's chapter, page and progress; TXT, Markdown and XTC books have no chapter part). Screenshots of every other screen are `screenshots/screenshot-<number>.bmp`. The picture is upright in the orientation you are holding the reader in, landscape included.

Alternatively, while reading a book, press **Confirm** (the default to open the reader bars; can be amended individually under **Settings → Controls → Button Actions**), then **More**, to open the reader menu and select **Take screenshot**. Or bind **Take screenshot** to a key or gesture under **Settings → Controls → Button Actions** (or **Gesture actions** on a touch screen): it works on every screen on any device, and is the way on the **Murphy M3**, which has no separate Power key (its Confirm key doubles as Power). The BOOX Picco has both a hardware Power key and a Down key, so **Power + Down** works there too.

---

## Supported Devices & Button Layouts

Eight devices are supported: the **Xteink X3**, **Xteink X4** and **Xteink X4 Classic** (buttons only), and the **Xteink X4 Pro**, **LilyGo T5 S3 Pro**, **Murphy M3**, **BOOX Picco** and **EEGO Reader A4** (buttons and a touchscreen). One experimental build is also available for the **Seeed reTerminal Sticky**.

### Device Summary

**Button-only devices** use the manufacturer's own button layout by default:

| Location | X4 | X3 | X4 Classic |
| --- | --- | --- | --- |
| **Bottom Edge** | **Back**, **Confirm**, **Left**, **Right** | **Back**, **Confirm**, **Left**, **Right** | **Back**, **Confirm**, **Left**, **Right** |
| **Right Side** | **Power**, **Up**, **Down**, **Reset** | **Down** | **Power**, **Down** |
| **Left Side** | | **Up** | **Up** |
| **Top Edge** | | **Power**, **Reset** | |

**Touchscreen devices** have fewer physical keys and make up the difference with the touchscreen:

| Device | Physical keys | Back / Confirm |
| --- | --- | --- |
| **X4 Pro** | Up, Down, Power | Capacitive Home key — **tap** for Confirm, **hold** for Back |
| **LilyGo T5 S3** | Down, Power | Capacitive Home key — **tap** for Confirm, **hold** for Back |
| **Murphy M3** | Confirm, Up, Down | **Confirm** key, and **press twice** for Back. **Hold** Confirm to sleep: there is no Power key |
| **BOOX Picco** | Up, Down, Power, slide switch | **Power** for Confirm, and **press twice** for Back |
| **EEGO A4** | Up, Down, Power | Capacitive Home key — **tap** for Confirm, **hold** for Back |

The T5 S3 has no **Up** key at all. On lists that follow **[Moving Through Lists](#moving-through-lists)** the side **Up** box stands in for it, and any list pages backward with a swipe — see **[Touch Controls](controls-and-touch.md#touch-controls)**.

Button layouts can be customised under **[Settings → Controls](settings.md#controls)**. On touch devices everything can also be driven by finger; touch never replaces a button, every key keeps its function, and all touch behaviour can be switched off.

### Xteink X3 and X4

Every button is a real key. On both, the four front buttons are two double keys: **Back** and **Confirm**, then **Left** and **Right**. The X4 has all its side keys on the right edge. The X3 has **Up** on the left, **Down** on the right, and **Power** and **Reset** on the top edge.

<img src="../images/devices/xteink-x4.svg" width="320" height="373" alt="Xteink X4. Below the screen, left to right: a double key for Back and Confirm, and a double key for Left and Right. Right edge, top to bottom: Power, a double key for Up and Down, Reset."> <img src="../images/devices/xteink-x3.svg" width="320" height="373" alt="Xteink X3. Below the screen, left to right: a double key for Back and Confirm, and a double key for Left and Right. Up on the left edge and Down on the right edge, near the top. Reset and Power on the top edge, with Reset to the left.">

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

**Up** is on the left edge, **Down** and the small **Power** key on the right, and a small **Reset** key on the top edge. The touch-sensitive **Home key** below the screen does the work of Back and Confirm, which have no keys of their own.

<img src="../images/devices/xteink-x4pro.svg" width="320" height="373" alt="Xteink X4 Pro. Left edge: Up. Right edge: Power near the top, with Down below it, level with Up. Top edge, at the right: Reset. Round Home key below the screen.">

| Key | Press | Hold |
| --- | --- | --- |
| **Power** | Twice quickly: reading light on or off | Turn on, or sleep |
| **Home key** | Works as **Confirm**: open the selected row. In a book: open the reader bars | Works as **Back**: go back, leave a book |
| **Up** / **Down** | In a book: previous / next page. In a list: move up / down | In a book: previous / next chapter. In a list: jump to the first / last row |
| **Reset** | Restart the device | |

To reach the Home screen, hold the **Back** box on the screen.

### Xteink X4 Classic

The X4's four keys below the screen and the X4 Pro's side keys: **Up** on the left edge, **Down** on the right, and **Power** above it, plus a built-in motion sensor (tilt page turns and auto-rotate). There is no touch screen and no reading light.

<img src="../images/devices/xteink-x4-classic.svg" width="320" height="373" alt="Xteink X4 Classic. Below the screen, left to right: a double key for Back and Confirm, and a double key for Left and Right. Right edge: Power near the top, with Down below it, level with Up on the left edge.">

| Key | Press | Hold |
| --- | --- | --- |
| **Power** | | Turn on, or sleep |
| **Back** | Go back, leave a book | Go to the Home screen |
| **Confirm** | Open the selected row. In a book: open the reader bars | |
| **Left** / **Right** | In a book: previous / next page. In a list: what the label says | In a book: previous / next chapter. In a list: page back / forward |
| **Up** / **Down** | In a book: previous / next page. In a list: move up / down | In a book: previous / next chapter. In a list: jump to the first / last row |

### LilyGo T5 S3 Pro

The reader uses two keys on the left edge and a touch-sensitive **Home key** below the screen. There is no Up, Back or Confirm key.

<img src="../images/devices/lilygo-t5s3.svg" width="320" height="373" alt="LilyGo T5 S3 Pro. Left edge: Power, marked BOOT, with Down, marked IO48, below it. Home key below the screen. Right edge, level with those two: the RST button with the PWR button below it, both marked do not press.">

| Key | Press | Hold |
| --- | --- | --- |
| **Power** (marked BOOT) | Twice quickly: reading light on or off | Turn on, or sleep |
| **Home key** | Works as **Confirm**: open the selected row. In a book: open the reader bars | Works as **Back**: go back, leave a book |
| **Down** (marked IO48) | In a book: next page. In a list: move down | In a book: next chapter. In a list: jump to the last row |

> [!WARNING]
> **Do not press the reset (RST) and power (PWR) buttons on the right edge.** They have no function in the reader, and pressing them can do harm. The reader cannot see the power button, and the reset button restarts the device at once, so neither gives it the chance to save first. To turn the device off, hold the **BOOT** key on the left. Use the reset button only if the device has frozen.

To turn back a page, tap the left side of the screen. To move up a list, tap the **Up** box at the side of the screen, or swipe. To reach the Home screen, hold the **Back** box on the screen.

### Murphy M3

There are only three keys that the reader can use, and none of them is Power or Back. **Confirm** does those jobs too. All three are on the right edge: **Up**, **Down**, then **Confirm**.

<img src="../images/devices/murphy-m3.svg" width="320" height="373" alt="Murphy M3. Right edge, top to bottom: Up, Down, Confirm. Left edge, near the bottom: the Reset button, marked do not press.">

| Key | Press | Press twice quickly | Hold |
| --- | --- | --- | --- |
| **Confirm** (the lowest key) | Open the selected row. In a book: open the reader bars | **Back**: go back, leave a book | **Sleep**. While asleep, hold it for about half a second to wake |
| **Up** / **Down** | In a book: previous / next page. In a list: move up / down | | In a book: previous / next chapter. In a list: jump to the first / last row |

> [!WARNING]
> **Do not press the reset button on the left edge.** It has no function in the reader, and pressing it can do harm. It restarts the device at once, so the reader gets no chance to save first. Use it only if the device has frozen.

- **Back**, **Left** and **Right** exist only as the boxes on the screen. Tap a box to press that button, and hold it to hold the button. To reach the Home screen, hold the **Back** box.
- Holding the Confirm box (the second one, labelled **Select** or **Open**) is the same as holding Confirm, so it puts the device to sleep.
- A press of Confirm takes effect after a short pause, because the device waits to see if a second press follows.
- A new screen takes about a second to appear. The press has registered, so there is no need to press again.

Double and long Confirm can be changed under **Settings → Controls → Button Actions**.

### BOOX Picco

The Picco has three keys, **Power**, **Up** and **Down**, a slide switch, and a touchscreen. There is no Back or Confirm key: **Power** does both jobs, and the boxes at the edge of the screen do the rest. **Power** sits near the top of the right edge, with **Up** and **Down**, a double key, further down; the microSD slot is low on the same edge, the slide switch in the lower part of the left edge, and the USB-C port in the bottom edge.

<img src="../images/devices/boox-picco.svg" width="320" height="373" alt="BOOX Picco. Right edge, top to bottom: Power, a double key for Up and Down, and lower down the microSD card slot. Left edge, in its lower part: the slide switch. Bottom edge, in the middle: the USB-C port.">

| Key | Press | Press twice quickly | Hold |
| --- | --- | --- | --- |
| **Power** | Works as **Confirm**: open the selected row. In a book: open the reader bars | **Back**: go back, leave a book | Turn on, or sleep |
| **Up** / **Down** | In a book: previous / next page. In a list: move up / down | | In a book: previous / next chapter. In a list: jump to the first / last row |

The **slide switch** turns the reading light on and off. **Settings → Controls → Slide Switch** makes it switch Dark Mode instead, or touch (off is **Touch Lock**: no touch anywhere, for reading by the keys alone), or nothing. Wherever it is set, the switch's position counts at start-up and each time it moves; in between, the light, Dark Mode and Touch Lock can still be changed on the screen.

A press of Power takes effect after a short pause, because the device waits to see if a second press follows. Single and double Power can be changed under **Settings → Controls → Button Actions**.

### EEGO Reader A4

Three keys and a touch screen: **Power** on the top edge, **Up** and **Down** on the right one. The round, touch-sensitive **Home key** below the screen does the work of Back and Confirm, which have no keys of their own.

<img src="../images/devices/eego-a4.svg" width="320" height="373" alt="EEGO Reader A4. Top edge, right of the middle: Power. Right edge, top to bottom: Up, near the top, and Down, a longer key. Small round Home key below the screen.">

| Key | Press | Hold |
| --- | --- | --- |
| **Power** | Twice quickly: reading light on or off, on a unit that has one | Turn on, or sleep |
| **Home key** | Works as **Confirm**: open the selected row. In a book: open the reader bars | Works as **Back**: go back, leave a book |
| **Up** / **Down** | In a book: previous / next page. In a list: move up / down | In a book: previous / next chapter. In a list: jump to the first / last row |

To reach the Home screen, hold the **Back** box on the screen.

The first three times it goes to sleep while plugged in, "Going to sleep" stays up for about ten seconds: the screen measures the voltage it needs to hold a still picture. A sleep that keeps the page on screen does not measure.

### Experimental Boards

Witch Reader is also built for the **Seeed reTerminal Sticky**, which its developers have not run it on. Its build comes with every release, marked experimental, because people asked for it. Expect rough edges: it may not start, sleep or wake properly, so back up the whole flash before the first install (the [README](../../README.md#installation) says how) and [tell us](https://github.com/jpirnay/witchhunt-reader/issues) what works. **Settings → System → System Information** shows **Board support: Experimental** on it.

From the board's description, not checked on a unit: one key is both Confirm (a press) and Power (hold it to sleep), there are **Up** and **Down**, and the touch screen does the rest. It has no USB Drive.

### On a Touch Screen

On the **X4 Pro**, the **LilyGo T5 S3**, the **Murphy M3**, the **BOOX Picco** and the **EEGO A4** (and the experimental Sticky), a finger does most of what the keys do:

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

There is much more in **[Touch Controls](controls-and-touch.md#touch-controls)**.

---

## Moving Through Lists

The firmware's lists are moving to one set of buttons, a screen at a time. So far these work this way: the **OPDS catalog** and the **OPDS servers** with their settings, **Settings** and the **reader menu**, the option lists and pickers they open (fonts, dictionaries, language, keyboard layouts, long option lists such as the time zone), the menus (file options, Home's More, clock, KOReader sync, weather settings, quick overrides), **File Transfer**'s choice of mode, **Customise Status Bar**, the **font manager**, **Reading Stats**' book list, the weather city search results, the screen shown when you finish a book and an EPUB's **[table of contents](reading.md#table-of-contents-chapter-selection)**. Other lists still behave as their own sections describe.

| Button | Press | Hold |
| --- | --- | --- |
| **Up / Down** | Move one row; tap twice quickly to jump a page | Jump to the first / last row (in Settings, the reader menu and Reading Stats' book list: switch to the previous / next tab) |
| **Left / Right** | Move one row, or the action the screen shows (in Settings, the reader menu and Reading Stats' book list on the X3, X4 and X4 Classic: switch to the previous / next tab) | Page back / forward; keep holding to keep paging |
| **Confirm** | Open the selected row | The same as a press |
| **Back** | Go back | Return to the Home screen (see below) |

A page jump moves the list by a screenful and keeps the selection on the same line of the screen. On the last screen it goes to the last row, and on the first screen to the first row.

The hints show which is which. **«** on the Left box and **»** on the Right box mean *hold to page*. The word after the arrow is what a short press does: **« Up** / **» Down** where Left and Right move the selection, the tab they switch to, such as **« Display** / **» Controls**, or the screen's own action, such as **« Search** / **» Info**. A box showing only **«** or **»** has no action for the selected row right now. A short press does nothing there, and holding it still pages.

Holding **Back** never throws away a change. Settings saves before going Home, and the reader menu closes the book as its **Go Home** item does, keeping the menu's changes. Inside a book, the lists opened over it (quick overrides, the pickers in the reader menu) and a file's options menu treat a held Back as a press.

A button action you set yourself under **Settings → Controls** comes first: give a long Left or Right press an action of its own and holding it no longer pages, and a short-press action on the page-turn keys (Up/Down) runs as well as the move.

On a device with a touch screen, tap a hint box to press that button and hold the box to hold it. A held **«** or **»** box pages once rather than over and over, so swipe to move through a long list quickly. Lists that work this way always show the side boxes **Up** and **Down**, so the T5 S3, which has no Up key, can always move up.

---

## Confirmation Dialogs (Questions)

When the reader asks before doing something (removing a book, clearing the cache, installing an update, saving a Wi-Fi password), the question has two buttons: the answer that leaves things as they are (**Cancel** or **No**) first, and the one that goes ahead (**Update**, **Start**, **Yes**...) second. Press the front button whose hint names your answer, or tap the answer on a touch screen. **Back** always answers **Cancel**; on the X4 Pro, the T5 S3 and the EEGO A4, so does holding the Home key.

A few questions have a third answer between the two, such as **Reset info** in a saved Wi-Fi network's options (**Cancel**, **Reset info**, **Forget**), or **Reset** when you clear a book's cache (**Cancel**, **Reset**, **Keep**). Their buttons are stacked one above the other. **Back** answers **Cancel** and carries its hint, and the two front buttons answer the other two.

---

[User Guide](../../USER_GUIDE.md) · [Next: Home Screen, Library, Sleep & Weather →](home-and-library.md)
