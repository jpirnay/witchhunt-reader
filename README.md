<p align="center"><img src="docs/images/logo.png" width="160" alt="Witch Reader logo: a smiling witch in a pointed hat with a star"></p>

# Witch(hunt) Reader

E-reader firmware for the Xteink X3, X4, X4 Classic and X4 Pro, the LilyGo T5S3 Pro, the Murphy M3, the BOOX Picco and the EEGO Reader A4, based on
[crosspoint-reader](https://github.com/crosspoint-reader/crosspoint-reader), a great piece of software by Dave Allie and
others. It reads EPUB, TXT, Markdown and XTC books, lays out their CSS properly, and sets text in Latin, Cyrillic,
Greek, Hebrew, Arabic, ten Indic scripts, Burmese, Chinese, Japanese and Korean, right to left and top to bottom
included.

Witch Reader started as an opinionated fork of crosspoint-reader and has since grown into an independent firmware of its
own. Both are built on the shared [FreeInk SDK](https://github.com/Free-Ink/freeink-sdk): we watch development on both
CrossPoint and the SDK, adopt what makes sense for this project, and offer our own developments back as upstream pull
requests (where they may or may not be used).

![Book pages on an Xteink X3 in English, Hebrew, Arabic, Hindi, Bengali, Tamil, Burmese, vertical Japanese, Chinese and Korean](docs/images/languages/gallery.png)

*Screenshots from an Xteink X3. Every script but Latin is set in a Noto font from the Font Manager.*

| Device | Chip | Touch | Notes |
| --- | --- | --- | --- |
| Xteink X4 | ESP32-C3 | no | software clock |
| Xteink X3 | ESP32-C3 | no | clock chip, motion sensor (tilt page turns, auto-rotate) |
| Xteink X4 Pro | ESP32-S3 | yes | PSRAM, clock chip, reading light |
| LilyGo T5S3 Pro | ESP32-S3 | yes | PSRAM, clock chip, reading light |
| Murphy M3 | ESP32-S3 | yes | PSRAM, clock chip, reading light |
| BOOX Picco | ESP32-S3 | yes | PSRAM, clock chip, reading light, slide switch, motion sensor (tilt page turns, auto-rotate) |
| Xteink X4 Classic | ESP32-S3 | no | PSRAM, clock chip, motion sensor (tilt page turns, auto-rotate) |
| EEGO Reader A4 | ESP32-S3 | yes | PSRAM, clock chip, reading light on some units |

The X4 Classic and the EEGO A4 are new here: what has been tried on them, and what has not, is in
[Board Support](docs/contributing/board-support.md#xteink-x4-classic-and-eego-reader-a4).

**Experimental:** every release also has a build for the **Seeed reTerminal Sticky** (ESP32-S3, touch), which has not
been run here: `firmware-sticky.bin` and `full-install-sticky.bin`. It comes from the board description in the shared
SDK, is compiled with every change, and is offered because people asked for it. Expect rough edges: it may not start,
sleep or wake properly. Back up the whole flash before the first install, and
[tell us](https://github.com/jpirnay/witchhunt-reader/issues) what works and what does not.

**Everything runs on the X3 and X4 as well.** The two ESP32-C3 boards have no PSRAM, and still get the whole reader:
TrueType and OpenType fonts, every script below with OpenType shaping and bidi, vertical Chinese, Japanese and Korean,
the hyphenation packs and Publisher Fonts. What they lack is mostly hardware: touch, a reading light, USB drive mode
(USB Transfer over the cable takes its place) and, on the X4, a clock chip; KOReader sync runs when a book closes
rather than in the background. The full list: [ESP32-C3 boards](docs/feature-comparison.md#esp32-c3-boards-x3-x4).

Want your device supported? Consider donating one: support for a board needs the board on the desk. [Open an issue](https://github.com/jpirnay/witchhunt-reader/issues) to arrange it.

## Installation

Flashing is done from the browser — no toolchain or driver install needed. Use a Chromium-based browser (Chrome, Edge, Opera) or a recent Firefox version (>151); older versions of Firefox and Safari do not support WebSerial.

1. Open the **[Witch Reader flasher](https://jpirnay.github.io/witchhunt-reader/)**. It offers the latest release, the
   four before it to go back to and, under **Show pre-releases**, any newer pre-release.
2. Pick your device, connect it over USB and press **Connect**. The page reads the device's partition table and
   says whether it is Witch Reader's. If it is not, it says how much room the table leaves Witch Reader. **Back up
   the whole flash** saves everything on the device as a file first, each piece checked against the chip; written
   back with **Custom file**, it returns the device to what it holds now. Do it before the first install over
   another firmware.
3. Choose what to write:
   - **Full install** (recommended): boot loader, partition table and firmware. Use it the first time, coming from
     the original firmware or CrossPoint, and whenever the page does not find Witch Reader's partition table. It is
     the fix when an X3 or X4 shows **Emergency mode**: the partition table it kept from its previous firmware has
     too little room for fonts, interface language and hyphenation, and the page says how much. It also brings a new
     boot loader, which no update does (see below). It replaces the original firmware for good: keep a backup if you
     may want it back.
   - **Update only**: just the firmware, on a device that already has Witch Reader's partition table, or on a BOOX
     Picco that keeps Onyx's (see below).
4. Leave **Install the web interface over USB afterwards** on, so the web pages work without Wi-Fi setup. Tick
   **Install language packs over USB afterwards** to put your interface language and its hyphenation on the card in
   the same go, without Wi-Fi either.

Everything on the SD card stays: books, progress, settings, Wi-Fi networks, fonts. The page says what a full install
resets in the device's own memory (the clock's last time, for one).

**Coming from 2.58 or older: five devices need the Full install once.** The boot loader changed in 2.60 on the
**Xteink X4 Pro**, **Xteink X4 Classic**, **Murphy M3**, **BOOX Picco** and **EEGO Reader A4**. An update over Wi-Fi, from
the card or with **Update only** works, but it keeps the old boot loader, and chapters are laid out as slowly as it
allows. The X3, the X4 and the LilyGo T5 S3 do not need it. The list, device by device:
[Devices that need one Full install](docs/user-guide/settings.md#devices-that-need-one-full-install-for-260).

The release page also lists `full-install-<device>.bin` for other flashing tools (written from 0x0) and the
firmware-only `firmware*.bin`. Updating without a computer still works: **Check for Updates** over Wi-Fi, or copy the
firmware `.bin` to the card and use **SD Firmware Update** (Settings → System). The flasher's **Custom file** takes a
test build from a pull request.

The [CrossPoint flash tools](https://crosspointreader.com/#flash-tools) install Witch Reader too: pick your device,
choose **Custom .bin** and upload the `firmware*.bin` from the [latest release](../../releases/latest). On an X4 Pro
they write the firmware only and keep the device's partition table, so an X4 Pro that still has its original table
needs the **Full install** above. The Murphy M3 is not listed there.

**BOOX Picco.** On its original firmware the Picco shows up as a USB drive with no port for the flasher: hold Power
and Volume Up (+) for more than 10 seconds, and it restarts into Onyx's recovery, which has one. **Back up the whole
flash first** (the flasher's **Back up the whole flash**, or `esptool read-flash 0 ALL picco-backup.bin`): Onyx's
firmware cannot be downloaded anywhere, and that backup is the only way back to it. The **Full install** gives the
Picco Witch Reader's partition table, with updates over Wi-Fi and from the card, and replaces Onyx's boot loader and
recovery. **Update only** keeps Onyx's table, boot loader and recovery and writes the firmware into Onyx's app slot
(0xE0000); Witch Reader cannot update itself there, so every later update comes from the flasher's Update only again.
Either way, Onyx's own firmware is replaced.

**Seeed reTerminal Sticky (experimental).** Its USB port is a serial bridge, which the flasher does not list. Use
esptool: back up first with `esptool --chip esp32s3 read-flash 0 ALL sticky-backup.bin`, then write
`full-install-sticky.bin` from the release page with `esptool --chip esp32s3 write-flash 0 full-install-sticky.bin`.
Updates after that come over Wi-Fi or from the card. USB Drive mode is not offered: the port is not the chip's own
USB.

For everything the reader does and how to use it, see the **[User Guide](USER_GUIDE.md)**. How it compares with
CrossPoint, feature by feature: **[Feature comparison](docs/feature-comparison.md)**.

## Languages and scripts

| Script | Languages (examples) | Layout | Fonts (Font Manager) | Hyphenation |
| --- | --- | --- | --- | --- |
| Latin, Cyrillic | English, German, French, Spanish, Vietnamese, Russian, Ukrainian, ... | full CSS layout, Vietnamese NFD recomposition | built in (Serif, Noto Sans), or any TrueType, OpenType or `.cpfont` | 20 languages; English built in, the others as downloadable packs |
| Greek | Greek | full CSS layout, tonos-insensitive search | any TrueType or OpenType font with Greek letters; the built-in reading fonts have none | a downloadable pack, for monotonic and polytonic spelling |
| Hebrew | Hebrew, Yiddish, Ladino, Judeo-Arabic | right to left, niqqud & cantillation, logical `יהוה` → `ה׳` (`U+05F3`), right-to-left page turns & progress bars | Noto Sans and Serif Hebrew (with IPA) | none |
| Arabic script | Arabic, Persian, Urdu, Pashto, Sindhi, Kurdish (18+ languages) | right to left, HarfBuzz OpenType joining, language tags, tajweed spans, end-of-ayah & number signs, Arabic stem fitting | Noto Naskh Arabic, Noto Sans Arabic (with IPA) | none |
| Indic, ten scripts | Hindi, Marathi, Nepali, Sanskrit, Bengali, Assamese, Punjabi, Gujarati, Odia, Tamil, Telugu, Kannada, Malayalam, Sinhala | OpenType shaping (conjuncts, reph, vowel signs), Indic inside RTL, Devanagari/Bengali headline stem fitting | Noto Sans and Serif per script (with IPA) | 12 languages, between syllables |
| Myanmar | Burmese, Mon, Shan, S'gaw Karen (18 languages) | OpenType shaping, syllable line breaks, Myanmar stem fitting | Noto Sans and Serif Myanmar (with IPA) | syllable breaks |
| Chinese, Japanese, Korean | Simplified/Traditional/Classical Chinese, Japanese, Korean | CLREQ/JLREQ/KLREQ punctuation, CJK–Latin spacing, ruby, emphasis dots, vertical text with tate-chu-yoko | Noto Sans and Serif CJK, per region | not needed |

Shaping is OpenType, done once when a chapter is laid out and identical to HarfBuzz on the shipped fonts; bidi follows
the Unicode 17 algorithm, with the book's `dir`, `<bdi>`, `<bdo>`, `unicode-bidi` and right-to-left page progression honoured.
A book that needs a font or a hyphenation pack it does not have offers to download it when it opens. The interface is
translated into 32 languages (among them Greek, Hebrew, Arabic and Persian, with a Saturday week-start option for calendars and
reading stats), and the on-screen keyboard offers 11 layouts — English, French, German, Spanish, Russian, Ukrainian,
Belarusian, Kazakh, Hebrew, **live-joined Arabic** (with visual-to-logical RTL caret) and **Greek**. StarDict
dictionaries work in horizontal and vertical text, automatically switch to the reading font for non-Latin/bilingual
definitions (with the **IPA phonetic alphabet** merged into all 26 Noto script families), shape both HTML and plain-text
Arabic/Indic/Myanmar entries, strip Hebrew niqqud/cantillation and Arabic harakat on retry, and offer "Did you mean?"
suggestions. For visual examples and a 4-way comparison with CrossPoint, CrossInk and Matcha Reader, see
**[Text Shaping, RTL, CJK & Vertical Formatting](docs/user-guide/languages-and-fonts.md#text-shaping-rtl-cjk--vertical-formatting)**.

## What this reader does differently

- **Speed:** pages render fast, the next ones are prepared in the background, and chapters are indexed during reading
  pauses, so the "Indexing" message shows up less often.
- **Layout:** floating figures with text wrapped around them, real tables (colspan, images inside), small caps,
  strikethrough, superscript and subscript, `line-height` and `font-size` from the book, drop caps, GIF, PNG and JPEG
  images, large-image placeholders, Markdown with headings, tables and code.
- **Memory:** where others run out, Witch Reader still works: on the X3 and X4 a chapter is laid out in an arena lent
  from the second framebuffer (on the S3 boards, in PSRAM), and hyphenation patterns come from packs on the SD card instead of the firmware image.
- **Fonts:** the Font Manager downloads TrueType, OpenType and `.cpfont` families over Wi-Fi; a book's own fonts can be
  used (Publisher Fonts); characters your font lacks are drawn from a Backup Font you choose, so a font you picked for
  its letter shapes also works for books in more than one script; sizes up to 26 pt (in 1 pt steps for
  TrueType/OpenType).
- **Library:** Books, Recent, New and Authors tabs, as file names, details or a cover grid; a Home screen of widgets
  (the book you read, shortcuts, clock, calendar, your week, weather, pictures) that you arrange in the web interface,
  or a cover carousel;
  a book information screen; bookmarks you can name, per book and across all books, that stay with their text when the
  layout changes; reading statistics.
- **Sync and network:** KOReader sync that lands on the exact page in both directions, OPDS 1 & 2 catalogs, Calibre, a web
  interface with file manager and settings, WebDAV, captive-portal login, weather.
- **Reading:** reader bars over the page with a Layout sheet that lays the page out again as you change the font, size,
  spacing or margins; named reading profiles, so many books share a font, a size and a layout; a search through the whole
  book that finds *café* when you type *cafe*.
- **Device:** a clock on every board, Dark Mode (on a schedule on the boards with a reading light), sleep screens with an
  information overlay, a transparent picture over the page or the weather forecast, user-defined actions for each
  button's single, double and long press, touch gestures on the X4 Pro, T5S3, Murphy, Picco and EEGO A4, a Bluetooth LE
  page-turn remote on every board.

## What this reader doesn't

* Great UI design is not necessarily/obviously not a forte of mine, so if you look for a polished look and feel, I would recommend going e.g. to [CrossInk](https://github.com/uxjulia/crossink), a great piece of work by uxJulia
* The most memory efficient reader might still be [MicroReader](https://github.com/CidVonHighwind/microreader) by CidVonHighwind
* PDF books (MOBI and AZW3 books become EPUBs in the web interface); Thai, Lao, Khmer and Tibetan; Nastaliq for Urdu and kashida justification for Arabic.
* Indic and Burmese book titles outside the reader draw in the font of the last book read, and are left out when it lacks
  their script; hyphenation for Romanian and Kazakh. The full list: **[Current Limitations](docs/user-guide/troubleshooting-and-limitations.md#current-limitations--roadmap)**.

All of them have their strengths and constraints (as has Witch reader), so they deserve a testrun before you decide which one is right for you

## Licence

The source code is under the [MIT License](LICENSE). A firmware file also contains wolfSSL (GPL) and LGPL libraries, so as
a whole it is passed on under the [GNU GPL, version 3](LICENSES/GPL-3.0.txt). Which part is under which licence, and where
to get the source of a firmware file: **[LICENSES](LICENSES/README.md)**.

## Credits

This firmware stands on the work of others, crosspoint-reader above all; **[CREDITS.md](CREDITS.md)** lists the
projects, the people whose code is ported here, the vendored libraries and the fonts. In releases after 2.60
the display of the LilyGo T5S3 Pro runs on [SQUID](https://github.com/Tcenova/squid) by Tcenova. How the fork came to its
name:
**[Project history](docs/project-history.md)**.
