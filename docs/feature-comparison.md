# Feature comparison with CrossPoint

A feature-by-feature comparison of **Witch Reader** against its ancestor,
**[CrossPoint Reader](https://github.com/crosspoint-reader/crosspoint-reader)**, focused on what a reader
sees and does on the device.

> **Snapshot of 2026-11-10;** verified against witchhunt-reader `2462c6cdd` (master) and
> crosspoint-reader develop `7f04359f6`. Each row was checked against the source code of both projects.
> The CrossPoint column describes its develop branch, which can be ahead of its latest release. Both
> projects change quickly, so treat this as a picture of one day, not a guarantee. The boards, interface languages and
> OPDS rows were checked again on 2026-12-15, for Witch Reader 2.58 and CrossPoint 2.1.0 (`67cd59b8e`). The row on
> trying text settings was added on 2026-12-16, against CrossPoint develop `608608f31`, and the one on the chip sleeping
> between page turns the same day, against `57c17e41b`. The row on characters the reading font lacks was added on
> 2026-12-25, against `bc9d22c67`. For Witch Reader 2.60 the rows that either project has changed since were checked
> again the same day, against the same commit. The bidi, shaping and speed figures were not measured again: they are
> from November 2026.

## At a glance

**Witch Reader is ahead on** complex scripts and book layout. It draws bidi text in the right order on
99.9% of the test lines (CrossPoint 52.6%), joins Arabic exactly as HarfBuzz does, shapes Burmese
(both shape the ten Indic scripts on develop), hyphenates Indic text, and sets Chinese, Japanese and Korean books in vertical
columns. It hyphenates 33 languages, uses TrueType fonts and a book's own fonts on every board, and picks
a font of the book's script by itself. In layout it adds floating images, small images inside a line of
text, grid tables of up to 8 columns with images in their cells, CSS line height, every CSS `white-space`
value, background pictures, full-resolution progressive JPEG and Markdown. It draws the characters your font lacks
from a second font you choose. While you read it prepares the next page and the next chapters. Its Library shows covers in every tab, and it keeps reading statistics,
bookmarks across books and printed page numbers, syncs KOReader progress automatically, lets every button
press be reassigned, keeps a clock on the X4, shows the weather, logs into Wi-Fi login pages and
transfers books over the USB cable. An update that does not start gives way to the version before it. It runs on the
LilyGo T5 S3 Pro and the Murphy M3. When both were last measured, in November 2026, it turned pages faster on the X3,
the X4 and the X4 Pro and as fast on the BOOX Picco, and on all four showed the page of a chapter it had not laid out
before sooner; CrossPoint reopened chapters a little sooner on the X4 and the Picco. Both have become faster since
([measured](#measured-speed-and-memory)).

**CrossPoint is ahead on** highlights and clippings, plugins on the device, indexed title and author search, word and
character spacing, a font of your choice in the menus, guide lines under the text, file rename and multi-delete on the
device, 34 interface languages. It runs on four
boards Witch Reader does not support (M5Stack PaperMono, Metalio E-Ink 4, Waveshare ESP32-S3-ePaper-3.97 and OnePage
Reader), plus the Seeed reTerminal Sticky, for which Witch Reader ships an experimental, untested release build.

**Since June, CrossPoint has caught up on** small caps, strikethrough, CSS font sizes and headings, drop
caps, grid tables, GIF images, transparent sleep overlays, named bookmarks, KOReader sign-up on the
device, a system information screen and grouped settings. The June summary named right-to-left text as
the one capability Witch Reader lacked; that no longer holds. **Since November** it has added a book's own fonts on the
boards with PSRAM, the next page drawn ahead on three boards, page turns that wait their turn, tap zones you can set,
the book's own paragraph indent and a KOReader sync before sleep.

For a broader reader's guide comparing **Witch Reader** with **CrossPoint**, **[CrossInk](https://github.com/uxjulia/CrossInk)**, and **[Matcha Reader](https://github.com/eszter007/matcha-reader)** — with X3 screenshots of complex-script shaping, Hebrew/Arabic RTL, CJK, and vertical Japanese formatting — see [Text Shaping, RTL, CJK & Vertical Formatting](user-guide/languages-and-fonts.md#text-shaping-rtl-cjk--vertical-formatting) in the User Guide.

Legend: ✅ supported · ⚠️ partial or limited · ❌ not supported.

Each section ends with a "Both have" line for features the two firmwares share.

## Rendering and typography

| Feature | Witch Reader | CrossPoint |
| --- | :---: | :---: |
| Floating images, text wrapping beside them | ✅ left and right | ❌ placed as blocks |
| Tables | ✅ grid up to 8 columns, sized by their text, cells aligned as the book says, `colspan` | ⚠️ grid up to 4 columns, sized by their text; rows with spanning cells stack |
| Images in table cells | ✅ inside the grid | ⚠️ the row stacks into one column |
| CSS `line-height` | ✅ ("Book's Style" line spacing) | ❌ |
| CSS background pictures | ✅ drawn with their box's text | ❌ |
| Boxed text (CSS borders, shaded backgrounds) | ✅ solid, dashed, dotted and double borders up to 3 px, shading; a box cut by a page stays open at the cut | ✅ borders on all sides, gray fill |
| Images inside a line of text | ✅ icons and symbols up to twice the line height, CSS `vertical-align` | ❌ placed as blocks |
| CSS `white-space` | ✅ all six values: kept spaces, tabs and line breaks, `nowrap`, `pre-line` | ⚠️ `pre`, `pre-wrap` and `break-spaces` keep spaces; `nowrap` and `pre-line` ignored |
| CSS `initial-letter` | ✅ 2 to 6 lines, raised or sunk | ⚠️ 2 to 6 lines, no raise or sink |
| Line spacing | ✅ 80–175 % in 11 steps, or the book's `line-height` | ✅ 100–175 % in 7 steps |
| Word spacing | ❌ | ✅ 50–200 % of a space |
| Character spacing | ❌ | ✅ −2 to +2 px |
| Paragraph indent | ✅ None, 0.5 to 2 em, or the book's own | ✅ 0 to 5 spaces, or the book's own |
| Margins | ✅ top and bottom set apart from left and right | ⚠️ one margin for all sides |
| Progressive JPEG | ✅ full resolution | ⚠️ 1/8 resolution |
| GIF images | ✅ including interlaced | ⚠️ interlaced GIFs show a placeholder |
| Large images | ✅ placeholder until Confirm; a tall image continues on the next page | ⚠️ shrunk to one page; a Placeholder mode for all images |
| Anti-aliasing | ✅ off, Fast (one refresh, the default on most boards) or Two-Pass, 5 text darkness levels (`Normal`, `Dark`, `Extra Dark`, `Maximum`, `Lighter`) | ✅ on/off |
| Guide dots between words | ✅ | ❌ |
| Guide lines under the text | ❌ | ✅ Reading Guidelines |
| Markdown (`.md`) | ✅ headings, lists, tables, code, rules, TOC, bookmarks, search, dictionary | ❌ shown as plain text |
| Text files (`.txt`) | ✅ headings found in the text, TOC, bookmarks, search, dictionary; laid out like an EPUB | ✅ laid out like an EPUB, without headings or TOC |

**Both have:** small caps, CSS `text-transform`, strikethrough, underline, superscript and subscript, CSS font sizes
and heading sizes, drop caps, horizontal rules, page breaks, avoiding widows and orphans, bionic reading
(CrossPoint calls it Focus Reading), JPEG and PNG images, a black-and-white image mode, kerning.

## Fonts

| Feature | Witch Reader | CrossPoint |
| --- | :---: | :---: |
| Built-in reader fonts | ✅ Serif (made from Source Serif 4 Caption) and Noto Sans, 10–26 pt (20–26 pt enlarged from 18 pt) | ⚠️ Noto Sans, 12–18 pt; Noto Serif and OpenDyslexic as downloads |
| Publisher fonts (the book's embedded fonts) | ✅ body text, accents or both, on every board | ⚠️ boards with PSRAM only: all but the body font (the default), or all text |
| A font of your choice in menus and titles | ❌ only their size, Normal or Large | ✅ a suitable family from the card |
| Characters the reading font lacks | ✅ drawn from a font you choose (Backup Font) or the built-in Noto Sans; a `.cpfont` font takes Noto Sans only | ⚠️ filled from Noto Sans when a downloadable font is built, not on the reader |
| A book in another script picks a font of that script | ✅ uses an installed family, or offers to download one | ❌ choose the font by hand |

**Both have:** font downloads on the device, `.cpfont` fonts from the SD card in the sizes they were
built at, a font converter (ours in the web interface, CrossPoint's on its website), TrueType and
OpenType files on ESP32-S3 boards. On the X3 and X4, see [Memory](#memory).

## Languages and scripts

| Feature | Witch Reader | CrossPoint |
| --- | :---: | :---: |
| Bidi algorithm (Unicode BidiCharacterTest, 91,707 lines) | ✅ 99.8% | ⚠️ 97.2% |
| Bidi order as drawn on a book page | ✅ 99.9% (honors `dir`, `<bdi>`, `<bdo>`, CSS `unicode-bidi`, Unicode 17 Hebrew/Arabic classes) | ⚠️ 52.6% (no `<bdi>`/`<bdo>`/`unicode-bidi`) |
| Hebrew divine name (`יהוה`) | ✅ `ה׳` with Hebrew geresh (`U+05F3`), matched in logical order across niqqud/cantillation and span boundaries | ⚠️ `'ה` with ASCII apostrophe, matched in visual order |
| Arabic, Persian and Urdu letter joining | ✅ HarfBuzz 14.5 GSUB/GPOS across all 3 Arabic blocks (100% match), language-system tags, tajweed diacritic spans, end-of-ayah & number signs | ⚠️ presentation forms: 15% identical glyphs; about 88% of book words look the same, 28% of words with vowel marks |
| Right-to-left page turning | ✅ buttons, taps, swipes, progress bars and Go to % follow the book | ⚠️ taps and swipes only |
| Indic scripts (Devanagari, Bengali, Tamil and 7 more) | ✅ 10 scripts shaped | ✅ 10 scripts shaped (`lib/OtShaper` / `ComplexShaper`, TTF and `.cpfont` shaping blobs; merged on develop) |
| Indic hyphenation | ✅ 12 languages, between syllables | ❌ |
| Indic text inside right-to-left text | ✅ | ❌ |
| Burmese (Myanmar script) | ✅ shaped (18 languages); lines break between syllables | ❌ not shaped |
| Regional CJK punctuation (CLREQ / JLREQ / KLREQ) & CJK–Latin spacing | ✅ distinct Simplified, Traditional, Japanese and Korean rules | ❌ |
| Vertical Chinese, Japanese and Korean | ✅ columns right to left, with ruby, emphasis dots and tate-chu-yoko; Chinese punctuation upright, placed and sized per CLREQ | ❌ |
| CJK emphasis dots (`text-emphasis`) | ✅ all 10 filled/open styles | ❌ |
| Hyphenation languages | ✅ 33: English built in, 32 as downloadable packs | ✅ 11, built in |
| Interface languages | ✅ 32, including Greek, Chinese, Japanese, Korean, Hebrew, Arabic and Persian (plus Saturday week start) | ✅ 34, including Arabic, Hebrew and Persian |
| CJK book titles in menus | ✅ interface packs (1.5–3.3 MB downloads) | ⚠️ only when the reader font covers CJK |
| Indic and Burmese book titles in menus | ⚠️ shaped in the last book's font, when it has the script | ❌ not shaped |
| On-screen keyboard layouts & RTL typing | ✅ 11 layouts (incl. Greek, Hebrew, Arabic), live-joined Arabic typing + visual-to-logical RTL caret | ✅ 10 layouts (no Greek; unjoined Arabic entry) |

**Both have:** a Hebrew, Arabic and Persian interface (text right to left, menus laid out left to right
in both), CJK line breaking and ruby in horizontal text (in vertical text, only Witch Reader sets CJK at
all), Hebrew and Arabic titles in the menus (built into the menu fonts), Latin and Cyrillic in the built-
in fonts, other scripts through SD-card fonts.

The bidi and shaping rows were measured 2026-11-10 against the Unicode 17 BidiCharacterTest and
HarfBuzz 14.5. The Indic row counts book words drawn the same as the reference.

## Reading, library and navigation

| Feature | Witch Reader | CrossPoint |
| --- | :---: | :---: |
| Next page drawn while you read | ✅ | ⚠️ on the X4 Pro, X4 Classic and EEGO A4; elsewhere only its glyphs are prepared |
| Next chapter laid out in the background | ✅ up to about 50 pages ahead, in reading pauses | ❌ the current chapter is laid out while you read it |
| Library index | ✅ New and Authors tabs, up to 2,000 books | ✅ Added, Title and Author tabs, up to 4,096 books |
| Search | ⚠️ by file name, in one folder or all | ✅ indexed title and author search |
| Cover grid in the Library | ✅ in every tab | ❌ text lists; covers on the Home screen only |
| Folder sorting | ✅ name, date, size or type | ⚠️ folders by name only; the Library tabs sort by title, author or date added |
| File actions on the device | ✅ move, new folder, mark read, info, set as sleep image | ✅ delete several at once, rename, move |
| Book info screen for books on the card | ✅ cover, metadata, paged description | ⚠️ for OPDS catalog entries only |
| Bookmarks across all books | ✅ | ❌ per book |
| Highlights and clippings | ❌ | ✅ saved to a Kindle-style `My Clippings.txt`, synced; 256 per book on the X3/X4 |
| Reading statistics | ✅ streaks, time, a list of every day, pages per minute, per-book estimate | ❌ not on the device; reading sessions go to its sync server |
| Finished-book screen | ✅ next in the series, mark read, move, more by the author | ✅ up to 3 books from the same folder |
| Go to printed page | ✅ | ❌ |
| Per-book settings while reading | ✅ font, images, hyphenation, bionic reading and more; or a named profile for many books | ⚠️ global text settings from the reader menu |
| Trying text settings on the page | ✅ the open page alone is laid out again, with only the row you press over it; the chapter follows behind it | ✅ with the Toolbar menu style: the page changes behind the Text panel, with the chapter laid out again |
| Dictionary (StarDict) | ✅ web installer; auto script font switch + IPA merged in all 26 Noto script families; shapes HTML & plain-text Arabic/Indic/Myanmar definitions; CJK longest-prefix & vertical text; strips Hebrew niqqud/cantillation/varika, Arabic harakat, French elisions; "Did you mean?" suggestions; look up words in a definition, 16 deep | ✅ looks up a selected phrase; look up words in a definition, 16 deep; ignores Hebrew and Arabic vowel marks; reader font only (no plain-text shaping or IPA script families) |
| KOReader progress sync | ✅ exact page, register on the device | ✅ exact text position, sign up on the device, own sync server, syncs clippings and bookmarks |
| Automatic sync | ✅ on closing a book; also on wake, sleep and while reading on ESP32-S3 boards | ⚠️ before sleep, when switched on (Sync On Sleep); else by hand |
| Auto-rotate | ✅ follows the way the device is held (X3, X4 Classic, Picco) | ❌ |
| Tilt page turn by a forward/back flick | ✅ as well as left/right (X3, X4 Classic, Picco) | ❌ left/right |

**Both have:** table of contents, footnotes and links with Back through the last three, go to percent,
named bookmarks, automatic page turn, every press counted when you turn several pages quickly, tilt page turn on the X3, screenshots, reading orientation, XTC
and TXT books, a configurable status bar, a Quick Resume sleep screen.

## System, network and input

| Feature | Witch Reader | CrossPoint |
| --- | :---: | :---: |
| Button actions | ✅ short, double and long press on every button, from one list of actions | ⚠️ front-button remap, a few long-press and Power choices |
| Touch on the reading page | ✅ every zone and gesture assignable; pinch, rotate, corner holds; hold a link to follow it, hold a word to look it up (assignable) | ✅ tap zones you can set, swipe page turns, edge swipes for the light, tap links, hold to select text |
| Bluetooth page-turn remotes | ✅ every board; on the X3/X4 in a book and on its settings screen | ✅ on the X3/X4 only inside a book |
| Bluetooth: what a remote's keys do | ✅ they press Page Forward and Page Back, so button actions, holds and reading statistics apply; a key swap for a remote that turns the wrong way; keys taught per remote press Page Forward or Back (short or long), Confirm or Back | ⚠️ their own path: up to 8 learned buttons per remote (pages, chapters, menu, clipping); its turns are not in the reading statistics (#4348) |
| Bluetooth: switching it on | ✅ Settings, or any button or gesture bound to Toggle Bluetooth Remote (which opens the pairing search when no remote is paired) | ✅ Settings, the reader menu, the quick-settings panel |
| Bluetooth: reconnecting | ✅ whichever paired remote wakes first | ⚠️ only the one chosen remote |
| The chip sleeps between page turns, to save battery | ⚠️ every board but the LilyGo T5 S3; on the Murphy M3 only while its light is off | ❌ only the Picco, while on USB power |
| Night mode (white on black) | ✅ Dark Mode, in the reader and every menu; on a schedule, from the light panel or the Picco's slide switch on the boards with a reading light | ✅ |
| Clock on boards without a clock chip (X4) | ✅ software clock, set by every Wi-Fi connection, or by any button or gesture bound to Sync Time | ❌ boards with a clock chip only |
| Time zone | ✅ list of 86, or detected from the IP address | ⚠️ list with automatic daylight saving, no detection |
| Weather panel (Open-Meteo forecast) | ✅ | ❌ |
| Sleep screen: transparent overlay | ✅ PNG over the reader page | ✅ PNG or BMP over the screen or the cover |
| Sleep screen: custom images as PNG | ✅ BMP or PNG | ⚠️ BMP only (PNG for overlays) |
| Sleep screen: book info band (title, chapter, progress) | ✅ | ❌ |
| Sleep screen: image order | ✅ random or sequential | ⚠️ random only |
| Wi-Fi with a login page (hotel, train) | ✅ detects it, shows a QR code to log in | ❌ |
| OPDS catalogs | ✅ OPDS 1 and 2, search, up to 8 servers | ✅ OPDS 1 and 2, search, up to 8 servers |
| Protected books: what the reader keeps of one on the card | ✅ enciphered, readable on this reader only | ⚠️ the chapters, laid-out pages and pictures, in the clear |
| An update that does not start | ✅ the version before it comes back by itself | ❌ flash it again from the card or over USB |
| Text files in an old encoding (GBK, Big5, Shift_JIS and others) | ✅ converted to UTF-8 in the web interface | ❌ |
| Edit a book's title, author and cover in the web interface | ✅ | ❌ |
| Plugins | ⚠️ in the web interface only | ✅ on the device and in the web interface |
| USB transfer over the serial cable (X3, X4) | ✅ MicroReader-compatible, with its Calibre plugin | ❌ |
| USB file manager plugin ([x4-filemanager-plugin](https://github.com/jpirnay/x4-filemanager-plugin)), X3 and X4 | ✅ | ❌ |

**Both have:** web upload, WebDAV, Calibre wireless, an EPUB optimizer, settings in the web interface,
OTA and SD-card firmware updates, USB drive mode on ESP32-S3 boards (both exclude the Sticky), reading-light control, a system
information screen, settings grouped in categories.

## Memory

| Feature | Witch Reader | CrossPoint |
| --- | :---: | :---: |
| Large folders | ✅ indexed on the SD card, bounded RAM | ❌ every name held in RAM |
| TrueType and OpenType fonts on the X3 and X4 (no PSRAM) | ✅ including shaping for Arabic, Indic and Burmese | ⚠️ `.cpfont` only |

## Boards

| Board | Witch Reader | CrossPoint |
| --- | :---: | :---: |
| Xteink X4 (ESP32-C3) | ✅ | ✅ |
| Xteink X3 (ESP32-C3) | ✅ | ✅ |
| Xteink X4 Pro (ESP32-S3) | ✅ | ✅ |
| LilyGo T5 S3 Pro (ESP32-S3) | ✅ | ⚠️ local build profile, no release |
| Murphy M3 (ESP32-S3) | ✅ | ❌ no build profile |
| Xteink X4 Classic (ESP32-S3) | ✅ | ✅ |
| Seeed reTerminal Sticky (ESP32-S3) | ⚠️ experimental (built and published with every release, untested on hardware by maintainers) | ✅ |
| M5Stack PaperMono (ESP32-S3) | ❌ | ✅ |
| Metalio E-Ink 4 (ESP32-S3) | ❌ | ✅ |
| EEGO Reader A4 (ESP32-S3) | ✅ | ✅ |
| Waveshare ESP32-S3-ePaper-3.97 (ESP32-S3) | ❌ | ✅ |
| OnePage Reader (ESP32-C61) | ❌ | ✅ |
| Onyx BOOX Picco (ESP32-S3) | ✅ on Witch Reader's partition table or Onyx's | ✅ |
| Touch screen | ✅ X4 Pro, T5 S3 Pro, Murphy M3, BOOX Picco, EEGO A4 | ✅ X4 Pro, Sticky, PaperMono and others |

Want your device supported? Consider donating one: support for a board needs the board on the desk. [Open an issue](https://github.com/jpirnay/witchhunt-reader/issues) to arrange it.

## ESP32-C3 boards (X3, X4)

The Xteink X3 and X4 run on an ESP32-C3 with about 380 KB of RAM and no PSRAM; the other boards
have an ESP32-S3 with PSRAM. In Witch Reader the reading features are the same code on both chips: TrueType fonts,
Publisher Fonts, every script with its shaping and bidi, vertical CJK and all 33 hyphenation languages work on the X3
and X4, and the screenshots in the README come from an X3. What the C3 boards miss is mostly hardware: no touch
screen, no reading light, no USB drive (the C3 has no USB OTG) and, on the X4, no clock chip. One feature is left out
for memory: KOReader sync in the background. CrossPoint keeps TrueType fonts, its Cover Grid home theme and part of
its clippings and Bluetooth support for boards with PSRAM. The X3 and X4 also have things most S3 boards lack: tilt
page turns and auto-rotate (X3; of the S3 boards only the Picco and the X4 Classic have the motion sensor), the Sunlight Fading Fix, and USB
Transfer over the serial cable.

### The same on the X3 and X4

| Feature | Witch Reader C3 | Witch Reader S3 | CrossPoint C3 | CrossPoint S3 |
| --- | :---: | :---: | :---: | :---: |
| TrueType and OpenType fonts | ✅ glyph store in flash | ✅ | ❌ `.cpfont` only | ✅ |
| TrueType glyphs fitted to the pixel grid (hinting) | ✅ own stem fitter, 8 KB; Arabic, Devanagari, Bengali and Burmese by their own lines; not yet the other eight Indic scripts | ✅ | — | ✅ FreeType's auto-hinter |
| Publisher Fonts (the book's own fonts) | ✅ | ✅ | ❌ | ✅ |
| Shaping: Arabic script, 10 Indic scripts, Burmese | ✅ | ✅ | ⚠️ 10 Indic scripts (`.cpfont` shaping blobs), Arabic presentation forms only, no Burmese | ⚠️ 10 Indic scripts, Arabic presentation forms only, no Burmese |
| Bidi (Hebrew, Arabic, mixed lines) | ✅ | ✅ | ⚠️ as on S3 | ⚠️ 52.6% of book lines right |
| Vertical CJK columns | ✅ | ✅ | ❌ | ❌ |
| Ruby, emphasis dots, tate-chu-yoko in columns | ✅ | ✅ | ❌ | ❌ |
| Dictionary in vertical text | ✅ | ✅ | ❌ | ❌ |
| CJK reading fonts | ✅ TrueType Noto CJK | ✅ | ⚠️ `.cpfont` only | ✅ TTF, OTF, TTC or `.cpfont` |
| CJK book titles in menus | ✅ interface packs | ✅ | ⚠️ only with a CJK reader font | ⚠️ only with a CJK reader font |
| Hyphenation | ✅ 33 languages, a pack copied to flash once | ✅ 33 languages, read at book open | ✅ 11 built in | ✅ 11 built in |
| Next chapter laid out in reading pauses | ✅ up to about 50 pages ahead | ✅ | ❌ | ❌ |

### What the X3 and X4 do not get

| Feature | Witch Reader C3 | Witch Reader S3 | CrossPoint C3 | CrossPoint S3 |
| --- | :---: | :---: | :---: | :---: |
| Touch screen | ❌ no digitiser | ✅ all but the X4 Classic; two fingers on the X4 Pro, T5 S3, BOOX Picco and EEGO A4 | ❌ | ✅ X4 Pro, PaperMono and others |
| Reading light | ❌ none fitted | ✅ all but the X4 Classic and some EEGO A4 units; warmth on the X4 Pro, BOOX Picco and EEGO A4 | ❌ | ✅ warmth on the X4 Pro |
| USB Drive | ❌ the C3 has no USB OTG | ✅ all but the experimental Sticky | ❌ | ✅ all but the Sticky |
| USB Transfer over the serial cable | ✅ | ❌ USB Drive instead | ❌ | ❌ |
| Clock | ⚠️ X3 chip; X4 software clock, uses more battery | ✅ hardware clock chip on every S3 board | ⚠️ X3 only | ✅ boards with a clock chip |
| KOReader sync in the background | ⚠️ on closing a book only | ✅ also on wake, sleep, while reading | ⚠️ before sleep, when switched on | ⚠️ before sleep, when switched on |
| Bluetooth page-turn remotes | ⚠️ in a book and on its settings screen; away while a new chapter is laid out and for a few seconds after (9 s from the turn on the X3), text without anti-aliasing while on, off while Wi-Fi is on | ✅ linked through background KOReader syncs, off on Wi-Fi screens | ⚠️ in a book only, paused while a chapter indexes | ✅ |
| Highlights and clippings | ❌ | ❌ | ⚠️ 256 per book | ✅ 1,024 per book |
| Cover Grid home theme | ✅ cover themes on both | ✅ | ❌ needs PSRAM | ✅ |
| Font area in flash | ⚠️ 3.0 MB (384 KB hold hyphenation) | ✅ 3.4 MB | — | — |
| Pages with large pictures when memory is short | ⚠️ coarser picture, fewer book fonts, a box or a restart as a last resort | ✅ PSRAM | not checked | not checked |

Checked in the code of both firmwares (Witch Reader 2820c9562, CrossPoint develop 7f04359f6; the rows on publisher
fonts and KOReader sync again on 2026-12-25, against `bc9d22c67`); the effect of the smaller font area on large CJK
books was not measured.

## Measured speed and memory

> **The tables that compare the two firmwares are from November 2026** (Witch Reader 2.53, CrossPoint of 2026-11-15).
> Both have become faster since, so read them as the state of that month. They will be replaced when both have been
> measured again. What changed in Witch Reader up to 2.60 comes first.

### What became faster up to 2.60

Our own measurements of Witch Reader before and after single changes, each on one device, with the same book and
settings on both sides. They were made with different books than the tables further down and do not include
CrossPoint, so the two cannot be combined.

| Device | What | Before | After |
| --- | --- | :---: | :---: |
| X3 | One size step on the Layout tab, page 132 of a long chapter | 6.2 s | 0.7–0.8 s |
| X3 | First open: from the page on screen to the whole chapter laid out, in two steps | 5.6 s; 5.0 s | 5.05 s; 4.6 s |
| X3 | First open: until the layout begins | 1.6 s | 1.15 s |
| X3 | Page turn in a `.txt` or `.md` file | 1.17 s | 0.86 s |
| X3 | A `.txt` of 1 MB laid out in the background | 63 s | 3.4 s |
| X3 | The same file: its first page | 1.67 s | 1.9–2.2 s (slower) |
| X4 Pro | Chapter laid out, new boot loader | 3.65 s | 2.5 s |
| X4 Classic | Chapter laid out, new boot loader | 4.5 s | 3.8 s |
| X4 Classic | Chapter laid out while its page is drawn | 3.9 s | 1.9 s |
| X4 Classic | Page turn | 0.89 s | 0.81 s |
| T5 S3 | Chapter laid out while its page is drawn | 6.8 s | 4.8 s |
| T5 S3 | Page turn | 1.49 s | 1.28 s |
| T5 S3 | One row down in a list | 1.18 s | 0.94 s |
| Murphy M3 | Chapter laid out, new boot loader | 3.4 s | 2.4 s |
| Murphy M3 | Asleep to Home, tap of Power | 2.99 s | 2.52 s |
| BOOX Picco | Chapter laid out, new boot loader | 2.65 s | 1.85 s |
| BOOX Picco | Asleep to Home, tap of Power | 3.03 s | 2.69 s |
| EEGO A4 | One size step on the Layout tab, page 132 of a long chapter | 7.3 s | 1.3 s |
| EEGO A4 | Chapter laid out, new boot loader | 3.8 s | 2.9 s |
| EEGO A4 | Chapter laid out while its page is drawn | 2.9 s | 2.1 s |
| EEGO A4 | Menu to page | 2.15 s | 1.88 s |
| EEGO A4 | Asleep to Home, tap of Power | 3.55 s | 3.33 s |

- "New boot loader" needs one [Full install](user-guide/settings.md#devices-that-need-one-full-install-for-260); an update
  alone does not bring it.
- On the X3 a first open of *Pride and Prejudice* (a chapter of 55 KB) took about 7 s before these changes and is about
  2.4 s shorter with all of them. That total is the sum of single measurements, not one run.
- The X4 was not measured after 2.58: none was at hand. It has the changes that do not depend on the screen.
- Page turns on the X3, the X4, the X4 Pro and the Picco were not the target of this work.

### Compared with CrossPoint, November 2026

> Measured on one Xteink X3, one X4, one X4 Pro and one BOOX Picco against CrossPoint develop `36b9430e`
> (2026-11-15) with its serial test API (PR #4458) and one unmerged fix, measured 2026-11-15 and 2026-11-16. Witch
> Reader on the X3 and the Picco: master `fbee8fa6f`, a development build after 2.53, measured 2026-11-17. On the X4
> and the X4 Pro: Witch Reader 2.53, measured 2026-11-15 and 2026-11-16 (the X4's rows marked † again on 2026-11-17
> with two later fixes; the X4 Pro's page turns on 2.52 and again after each 2.53 change, within 10 ms each time).
> All builds are development builds. One script drove both firmwares through their serial test APIs: a press, then a
> wait until the screen has settled, which includes a 250 ms quiet window on both. Same book (*The Odyssey*, Book IV,
> 8,077 words), the same settings as far as both have them: Noto Sans 14 pt (the one built-in font both have), 38 px
> line pitch, justified, hyphenation on, a full refresh every 15 pages. Medians of 30 page turns and of 3 to 5 opens.
> Opens without a cache and turns into the next chapter ran three times each, except CrossPoint's on the X3 and the
> X4 Pro (once each). "Page on screen" and "page complete" come from each firmware's log, for both alike: the panel
> refresh that shows the page, and the one that puts its AA on the panel. The screen settles 0.3 to 0.6 s later
> (CrossPoint on the X4 Pro: 1.3 s later, while it lays out more pages). "Chapter laid out" is when the layout of the
> whole chapter is done.

**X3**

| | Witch Reader | CrossPoint |
| --- | :---: | :---: |
| Page turn, no AA | 0.93 s | 1.02 s |
| Page turn, AA in two passes | 1.37 s | 1.77 s |
| Page turn, AA in one pass | 1.08 s | ❌ not available |
| Turn into the next chapter, AA in two passes | 1.72 s ¹ | 1.94 s |
| Reopen a chapter, cache kept, AA in two passes | 2.4 s | 4.4 s |
| Open a chapter, cache deleted: page on screen, no AA | 3.4 s | 5.1 s |
| Open a chapter, cache deleted: page complete, AA in two passes | 6.56 s | 6.02 s |
| Open a chapter, cache deleted: chapter laid out, AA in two passes | 6.1 s | not measured ² |
| Boot to Home | 4.6 s ³ | 6.0 s |
| Free heap in the reader at rest (largest block) | 69 KB (55 KB) | 103–143 KB (94–115 KB) |
| Lowest free heap since boot | 45.5 KB | 30.8 KB |

¹ The next chapter was already laid out, during the last pages of this one. The turn waited for the layout of the
chapter after it, which had started 0.3 s before the press. The same turn without that (one page back, then on):
1.56 s.
² CrossPoint shows the page once its first 8 or 9 pages are laid out and lays out the rest as the pages are turned to,
not while the page is up, so its log gives no time for the whole chapter.
³ With the tester's own settings and 24 font families on the card; 4.4 s with the benchmark settings.

Witch Reader turns pages, turns into the next chapter and reopens a chapter faster in every mode, and shows the first
page of a chapter it has not laid out 1.7 s sooner without AA. With AA, CrossPoint completes that page sooner, by
0.5 s: it adds the AA as soon as the page is on screen. In the build measured, Witch Reader on the X3 added the AA to
that page once the whole chapter was laid out, 0.4 s after the end of the layout. Since #823 it adds it while the
chapter is still being laid out (gray on the panel at 4.08 s instead of 6.58 s in #823's bench, two passes).

At rest, CrossPoint has more of the X3's heap free, because Witch Reader keeps a second 52 KB framebuffer. It holds
the pre-rendered next page and the page under the AA planes, and chapter builds and cover decodes borrow it as
scratch. CrossPoint runs with one framebuffer and allocates a 48 KB copy of the page for each AA page. At the lowest
point of its run, CrossPoint had less heap free than Witch Reader.

**X4**

| | Witch Reader 2.53 | CrossPoint |
| --- | :---: | :---: |
| Page turn, no AA | 1.01 s | 1.17 s |
| Page turn, AA in two passes | 1.29 s | 1.41 s |
| Page turn, AA in one pass | 1.05 s | ❌ not available on the X4 |
| Turn into the next chapter, AA in two passes | 1.96 s † ⁴ | 2.02 s |
| Reopen a chapter, cache kept, AA in two passes | 3.2 s | 3.0 s |
| Open a chapter, cache deleted: page on screen, no AA | 4.2 s † | 4.6 s |
| Open a chapter, cache deleted: page complete, AA in two passes | 7.0 s † | 5.0 s |
| Open a chapter, cache deleted: chapter laid out, AA in two passes | 6.6 s † | not measured ² |
| Boot to Home | 3.9 s | 3.9 s |
| Free heap in the reader at rest (largest block) | 80 KB (66 KB) | 150 KB (115 KB) |
| Lowest free heap since boot | 53.2 KB † | 48.2 KB |

† Measured again on 2026-11-17 with two fixes the bench led to, which come with the release after 2.53: a first open
lays its chapter out in the borrowed framebuffer from the start (#802), and the next chapter is laid out while you
read the last pages of this one (#805). 2.53 itself: 3.7 s, 5.0 s, 7.8 s, 7.5 s and 23.0 KB.
⁴ The new chapter's page is on screen after 1.0 s. Into a chapter laid out already: 1.76 s against 1.53 s.

On the X4 Witch Reader turns pages faster in every mode, shows the page of a chapter it has not laid out before
sooner, and turns into the next chapter as fast. CrossPoint reopens a chapter a little sooner, and after an open
without a cache it completes the page with its AA about 2 s sooner: it adds the AA once part of the chapter is laid
out, Witch Reader in the build measured once the whole chapter is (since #823 a borrowed build's page gets it during
the build; not measured on the X4). At rest CrossPoint has more heap free, for the reason given under the X3.

**X4 Pro**

| | Witch Reader 2.53 | CrossPoint |
| --- | :---: | :---: |
| Page turn, no AA | 1.17 s | 1.22 s |
| Page turn, AA in one pass | 1.36 s | 1.75 s |
| Page turn, AA in two passes | 1.91 s | ❌ not offered on the X4 Pro |
| Reopen a chapter, cache kept, AA (each firmware's default) | 3.5 s | 4.1 s |
| Open a chapter, cache deleted: page on screen, no AA | 3.7 s | 4.9 s |
| Open a chapter, cache deleted: page complete, AA | 5.0 s in two passes, 5.0 s in one | 8.7 s |
| Open a chapter, cache deleted: chapter laid out, AA | 4.5 s | not measured ⁵ |

⁵ CrossPoint went on laying out the chapter while the page was up; it had 23 pages laid out when the run left the
reader 1.5 s after the screen had settled, so its log gives no time for the whole chapter.

AA was each firmware's default when measured: two passes on the X3 for both, and two passes on the X4 Pro for Witch Reader while CrossPoint always uses one pass. Since 2.56, Witch Reader defaults to **Fast** (one pass on every X4 Pro panel; **Two-Pass** is an option). On the X4 Pro Witch Reader opens a chapter without
a cache faster in every mode, and turns AA pages faster; without AA the two turn pages alike. Without AA CrossPoint
reopened a chapter slightly faster (2.6 s against 2.8 s, measured before the last of 2.53's changes to opening a
book). Witch Reader's default binds "skip 10 pages" to a double press of the page keys, which then made every single
press wait out the double-press window (about 0.33 s on the X3); it was set to Ignore for these runs. A single press
no longer waits for that double (`ButtonEventManager::shortGoesAheadOfDouble()`).

**BOOX Picco**

| | Witch Reader | CrossPoint |
| --- | :---: | :---: |
| Page turn, no AA | 1.12 s | 1.12 s |
| Page turn, AA in one pass | 1.14 s | ❌ not available on the Picco |
| Page turn, AA in two passes | 1.64 s | 1.62 s |
| Turn into the next chapter, AA in two passes | 1.69 s | 1.61 s |
| Reopen a chapter, cache kept, AA in two passes | 1.73 s | 1.56 s |
| Open a chapter, cache deleted: page on screen, no AA | 1.31 s | 1.59 s |
| Open a chapter, cache deleted: page complete, AA in two passes | 1.84 s | 2.04 s |
| Open a chapter, cache deleted: chapter laid out, AA in two passes | 2.8 s | 3.9 s |
| Boot to Home | 3.4 s | 3.3 s |
| Free internal heap in the reader at rest | 173 KB | 165 KB |
| Lowest free internal heap since boot | 150 KB | 127 KB |

Both firmwares drew AA in two passes on the Picco by default when this was measured; Witch Reader's Fast
anti-aliasing (one pass, the default since 2.56) is a choice there, and CrossPoint has no one-pass path for this panel. The two turn pages alike, with or without AA. After an open
without a cache Witch Reader shows the page sooner, completes it with its AA sooner and has the whole chapter laid out
a second sooner: it adds the AA to the page while the rest of the chapter is laid out. CrossPoint shows the page once
part of the chapter is laid out, adds the AA, and lays out the rest while the page is up. CrossPoint turns into the
next chapter, reopens a chapter and boots sooner, by 0.08, 0.17 and 0.13 s: on a reopen Witch Reader's page and its AA
reach the panel 0.13 and 0.16 s later. Witch Reader keeps more of the internal heap free.

## Rendering comparisons

Rendering examples from [Alice in Wonderland](https://www.gutenberg.org/ebooks/28885).

> These screenshots were taken on 2026-06-16 for the original README and have not been retaken. Both
> firmwares have changed since; the tables above give the current state.

| Item 	|Witch Reader |	Micro Reader 1) 2) | CrossPoint |	
| --- | --- | --- | --- | 
| Floating images 1 | <img src="images/comparison/01_leftfig.png">  | <img src="images/comparison/01_leftfig_mr.png"> | <img src="images/comparison/01_leftfig_cpr.png">   |    
| Floating images 2 | <img src="images/comparison/02_rightfig.png">  | <img src="images/comparison/02_rightfig_mr.png">   | <img src="images/comparison/02_rightfig_cpr.png">   |    
| CSS Rendering | <img src="images/comparison/03_render.png"> <br> <img width="480" height="800" alt="screen" src="https://github.com/user-attachments/assets/ee11c062-b3cf-4543-8954-7e45f77ba772" /> | <img src="images/comparison/03_render_mr.png">  | <img src="images/comparison/03_render_cpr.png"> |    
| Graphics | <img src="images/comparison/04_graphic.png">  | <img src="images/comparison/04_graphic_mr.png">  | <img src="images/comparison/04_graphic_cpr.png">  |    
| Images in tables | <img src="images/comparison/05_tablegraphic.png">  | <img src="images/comparison/05_tablegraphic_mr.png">  | <img src="images/comparison/05_tablegraphic_cpr.png">  |    

1) Apologies for the poor image quality of the microreader screenshots, i needed to make photos with my mobile, as I couldn't figure out how to create screenshots from within the reader

2) The Rendering of the Mouse poem in MicroReader is even more refined, it manages to deal with different font sizes, too
