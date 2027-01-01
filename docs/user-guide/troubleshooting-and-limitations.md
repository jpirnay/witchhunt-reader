[← User Guide](../../USER_GUIDE.md) · [Getting Started](getting-started.md) | [Home & Library](home-and-library.md) | [Reading](reading.md) | [Controls & Touch](controls-and-touch.md) | [Transfer & Sync](transfer-and-sync.md) | [Languages & Fonts](languages-and-fonts.md) | [Settings](settings.md) | **Troubleshooting**

# Troubleshooting & Limitations

This page lists known limitations of the current firmware and solutions for recovery, crashes, language/hyphenation packs, emergency mode, and cache problems.

For Wi-Fi, browser connection, upload and saved-password issues, see also **[Network & Upload Troubleshooting](../troubleshooting.md)**.

## On this page

- [Current Limitations & Roadmap](#current-limitations--roadmap)
- [Troubleshooting & Recovery](#troubleshooting--recovery)
  - [Chapters Are Laid Out as Slowly as Before 2.60](#chapters-are-laid-out-as-slowly-as-before-260)
  - [An Update That Does Not Start](#an-update-that-does-not-start)
  - [Escaping a Bootloop](#escaping-a-bootloop)
  - [Recovery Firmware Mode](#recovery-firmware-mode)
  - [Crash Reports & Serial Logs](#crash-reports--serial-logs)
  - [Interface Stuck in English After an Update](#interface-stuck-in-english-after-an-update)
  - ["Emergency Mode" on the Way to Home (X3, X4)](#emergency-mode-on-the-way-to-home-x3-x4)
  - [Characters in a Book Show as Boxes or Question Marks](#characters-in-a-book-show-as-boxes-or-question-marks)
  - ["Error in the Book"](#error-in-the-book)
  - [Books No Longer Hyphenated After an Update](#books-no-longer-hyphenated-after-an-update)
  - [A Picture in a Book Still Looks as It Did Before an Update](#a-picture-in-a-book-still-looks-as-it-did-before-an-update)
  - [Broken Cache or Config](#broken-cache-or-config)

---

## Current Limitations & Roadmap

Please note that this firmware is currently in active development. The following features have known limitations:

- **Cover Images:** Large cover images embedded into EPUB require several seconds (~10s for ~2000 pixel tall image) to convert for the sleep screen and home screen thumbnail. Uploading the book with **Optimize EPUB** in the web interface's File Manager, or optimizing it there afterwards, resizes them and speeds this up (see [Optimizing EPUBs](../webserver.md#optimizing-epubs)).
- **Right-to-left scripts (Hebrew, Arabic, Farsi, Urdu):** Lines run right to left, and so do a book's pages (see **[Books That Turn Right to Left](reading.md#books-that-turn-right-to-left)**). In a book, Arabic-script letters are joined only in a TrueType family that has them (see **[Supported Languages](languages-and-fonts.md#supported-languages)**). Outside a book, titles are joined by the menu fonts' Arabic: lam-alef is their only ligature, and vowel marks are centred over their letter.
- **CJK (Chinese, Japanese, Korean):** Books break lines and space punctuation by CJK rules; install your language's font from the **Font Manager**. Installing the **ChineseUI**, **ChineseTradUI**, **JapaneseUI** or **KoreanUI** interface pack from the Font Manager draws CJK book titles, authors and chapter names outside a book (without them, characters the menu fonts lack show as boxes). There is still no CJK keyboard. Vertical text has the limits listed under **Vertical Text** in **[Reader Settings](settings.md#layout--spacing)**.
- **Indic scripts (Hindi, Bengali, Tamil, Malayalam and the others under [Supported Languages](languages-and-fonts.md#supported-languages)) and Burmese:** The menu fonts have no Indic or Burmese letters. Book titles, chapter names and the TOC in an Indic script or Burmese are drawn in the reader's font (in the reader, the book's own; on the Library, Home and the other screens that list books, the font of the last book you opened) and shaped there, conjuncts and all, when that font has the script; a title in a script that font lacks is left out, so a Tamil title shows after you read a Tamil book, not after a Hindi one. A font that cannot be shaped (a bitmap font) places the vowel signs but draws a conjunct with a visible virama. A Hebrew or Arabic title reads right to left.
- **Maths and arrows in the built-in fonts:** Serif has the common ones (→ ← ↑ ↓ ≤ ≥ ≠ ≈ ∞ √ ∑ ∏ ∫) but not ∀ ∃ ∈ ∩ ∪ ⇒ ↔ and the like; Noto Sans has none of them. What is missing shows as �. For a book that needs them, use a TrueType or OpenType font that has them as your reading font or as your **[Backup Font](languages-and-fonts.md#backup-font-characters-your-font-lacks)**.
- **Hyphenation:** Romanian and Kazakh have no hyphenation patterns to make a **[hyphenation pack](languages-and-fonts.md#hyphenation-packs)** from. Books marked as Ancient Greek (`grc`) are not hyphenated. Hungarian's pack is built from an older, smaller set of patterns (2003): about 4 words in 100 break differently than with the current set.

---

## Troubleshooting & Recovery

### An Update That Does Not Start

A new version stays only once it has drawn its first screen. If it crashes or hangs before that, the version from before the update comes back with the next start: after a crash on its own, after a hang when you press **Reset**. The reader then shows **Update undone** once, with the version it runs, on the way to Home.

- Do not switch the reader off or press **Reset** before the first screen after an update: that undoes the update too. Install it again in that case.
- A new version that cannot read the SD card goes back at once.
- An X3 or X4 that still has another firmware's bootloader (installed from the SD card or over Wi-Fi, never with the web flasher's **Full install**) may not support this. A version that does not start then has to be replaced with **[Recovery Firmware Mode](#recovery-firmware-mode)** or over USB.

### Chapters Are Laid Out as Slowly as Before 2.60

On an **X4 Pro**, **X4 Classic**, **Murphy M3**, **BOOX Picco** or **EEGO A4** part of the speed-up of 2.60 comes with a new boot loader, and an update over Wi-Fi or from the card does not bring it. One **Full install** with the web flasher does. See **[Devices That Need One Full Install for 2.60](settings.md#devices-that-need-one-full-install-for-260)**.

### Escaping a Bootloop

If the device is stuck in a bootloop, press and release the **Reset** button. Then press and hold the configured **Back** button and the **Power** button to boot to the Home Screen.

### Recovery Firmware Mode

Hold **Up + Power** while booting (or **Down + Power** on boards where **Up** is a boot strap pin — **X4 Pro** and **X4 Classic**) to boot straight into **SD Card Firmware Update** and flash a firmware `.bin` file from the SD card. *(Requires a dual-slot partition table; not available on a BOOX Picco still running Onyx's single-slot stock partition table.)*

### Crash Reports & Serial Logs

**After a crash** the reader writes `/crash_report.txt` at the top of the SD card when it starts again: the firmware version, what went wrong, the last lines of the log and the stack. Attach it to your issue ticket. A restart by the watchdog writes one only when the reader caught the crash first, so a report is not replaced by an empty one. The file is a `.txt`, so the Library's Books tab and **All Files** list it, but it does not appear in Recent, New or Authors (see **[Recent, New and Authors Tabs](home-and-library.md#recent-new-and-authors-tabs)**).

You can also download a full diagnostic bundle from the web interface's **Diagnostics** page (**Download report**).

If you need live serial monitor logs for an issue ticket, connect the device to a computer and start a serial monitor — either [Serial Monitor](https://www.serialmonitor.org/) or:

```bash
pio device monitor
```

### Interface Stuck in English After an Update

Every interface language except English reads its pack from the card (`/.crosspoint/lang/`). Pick your language again under **Language** (**Settings → System**) to download it, or copy it there by hand (see **[Interface Languages](languages-and-fonts.md#interface-languages)**).

If the pack is there and the interface stays English, look at **System Information**, in its Flash section:

- **Language** shows the language's code and, when its pack is not in use, why (`no pack`, `bad pack`, `no flash area`, `area too small`, `build`, `mmap`, `CRC`; `card` means it is in use, read from the card in emergency mode).
- **Flash area** shows where the reader keeps it ("spiffs 3.4 MB" as flashed by us; "PSRAM + card" or "-" when the partition table has no room for it, with the table's `spiffs` partition on the line below; see the X4 Pro note under **[Interface Languages](languages-and-fonts.md#interface-languages)**).

Please quote both rows in a bug report; the serial log names the same in lines starting `[FLA]`, `[FLP]` and `[I18N]`.

### "Emergency Mode" on the Way to Home (X3, X4)

The device kept the partition table of the firmware it had before (an install over its original firmware, or an SD card or OTA update from another firmware), and that table has no `spiffs` partition for Witch Reader's flash area, or a smaller one than ours (3.4 MB; the X3's original table has 1 MB). The reader keeps its fonts, the interface language and hyphenation patterns there.

It still works: where the area has no room for the interface language or the hyphenation patterns, they are read from the SD card instead (System Information's **Language** row then reads, for German, `DE: card`), and a chapter in a hyphenated language takes longer to prepare (about two to three times as long for German on an X3). TrueType fonts may not load.

We strongly recommend a **Full install** with the [Witch Reader flasher](https://jpirnay.github.io/witchhunt-reader/): it writes our partition table, and the SD card keeps everything. A device that cannot be flashed over USB keeps working as it is. The notice is shown once per layout; **System Information** shows "Emergency mode" in its Flash section until the table is ours. The X4 Pro, X4 Classic, T5 S3, Murphy M3, BOOX Picco and EEGO A4 keep the area in their PSRAM instead (see **[Interface Languages](languages-and-fonts.md#interface-languages)**) and never run in emergency mode.

### Characters in a Book Show as Boxes or Question Marks

Your reading font does not have these characters. The sign shown in their place depends on the font: often �, a question mark in a black diamond, or a box.

- **Single words or signs** in a book you can otherwise read: keep your reading font and choose a **Backup Font** that has the missing characters (**Settings → Reader → Reader Font**). See **[Backup Font](languages-and-fonts.md#backup-font-characters-your-font-lacks)** for the steps and for which font has which script.
- **You chose a Backup Font and nothing changed:** either that font lacks the characters too, or your reading font is a `.cpfont`, which can only be used alone. The Backup Font screen says so in that case.
- **The whole book:** install a font of its script from the **Font Manager**; the reader uses it by itself (see **[Reading Fonts](languages-and-fonts.md#reading-fonts)**).
- **Titles in menus, not text in books:** see the CJK and Indic entries under **[Current Limitations](#current-limitations--roadmap)**.

### "Error in the Book"

The chapters of an EPUB are files of markup, and some books have mistakes in it: an end tag that is missing or is another one's, a quote left out, a `<` that should have been written `&lt;`. The reader reads on past such a mistake and shows the text behind it, as a web browser does, and says nothing. Something may look different from what was meant: where the end of an italic passage is missing, the rest of its paragraph is italic too.

It says so only where text is missing:

- **Error in the book: chapter may be cut short** (on a page of the chapter): a part of the text could not be told from the markup, or the file ends in the middle.
- **Error in the book: this chapter cannot be read** (in place of the chapter): nothing in the file could be read as text.

No setting changes that; the file itself has the mistake. If the book was copied or downloaded only in part, copy it again.

### Books No Longer Hyphenated After an Update

Every language except English now hyphenates with a downloadable pack. With **Hyphenation** on, opening such a book offers its pack; if you answered **No**, install it from its row in the Font Manager (**Hyphenation-German** and so on) — see **[Hyphenation Packs](languages-and-fonts.md#hyphenation-packs)**.

### A Picture in a Book Still Looks as It Did Before an Update

The reader keeps the pictures it has drawn in the book's cache and does not draw them again when an update changes how pictures are drawn. Open the book's menu in the library (hold **Right**, or touch the book and hold on a touch screen) and choose **Delete Book Cache**; the book then draws its pictures again. **Clear Reading Cache** under **[System Settings](settings.md#maintenance--reading-stats)** does it for every book.

### Broken Cache or Config

If you hit persistent issues caused by a broken cache or config, delete the `.crosspoint` directory on your SD card — or, less destructively, delete only `settings.json`, `state.json`, or the specific `epub_*` cache directories inside `.crosspoint/`.

---

[← Previous: Settings Reference](settings.md) · [User Guide](../../USER_GUIDE.md)
