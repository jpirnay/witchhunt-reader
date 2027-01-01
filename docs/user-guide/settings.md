[← User Guide](../../USER_GUIDE.md) · [Getting Started](getting-started.md) | [Home & Library](home-and-library.md) | [Reading](reading.md) | [Controls & Touch](controls-and-touch.md) | [Transfer & Sync](transfer-and-sync.md) | [Languages & Fonts](languages-and-fonts.md) | **Settings** | [Troubleshooting](troubleshooting-and-limitations.md)

# Settings Reference

This page mirrors the four tabs of the device's **Settings** screen — **Display**, **Reader**, **Controls**, and **System** — so you can quickly find any setting and what each option does. Most settings can also be changed from a browser via the web interface's **[Settings page](../webserver.md#6-settings)**.

The Settings screen opens on the tab bar: **Confirm** moves to the next tab, **Down** enters its list, and **Back** on a row returns to the bar (on the bar it saves and returns Home). **Hold Up / Down** to switch to the previous / next tab: it opens where you left it. On the X3, X4 and X4 Classic, a press of **Left / Right** does the same, from the bar or from any row. Moving within a tab follows **[Moving Through Lists](getting-started.md#moving-through-lists)**.

## On this page

- [Display](#display)
  - [Screen, Sleep & Refresh](#screen-sleep--refresh)
  - [User Interface](#user-interface)
- [Reader](#reader)
  - [Orientation](#orientation)
  - [Fonts & Font Manager](#fonts--font-manager)
  - [Layout & Spacing](#layout--spacing)
  - [Images & Embedded Style](#images--embedded-style)
  - [Hyphenation, Dictionary, Aids & Status Bar](#hyphenation-dictionary-aids--status-bar)
- [Controls](#controls)
- [System](#system)
  - [Language, Keyboards & File Visibility](#language-keyboards--file-visibility)
  - [Network](#network)
  - [Tools](#tools)
  - [Maintenance & Reading Stats](#maintenance--reading-stats)
  - [System Update](#system-update)

---

## Display

### Screen, Sleep & Refresh

- **Reading light** *(devices with a frontlight or backlight only)*: On/off, brightness, warmth (two-channel devices) and whether waking restores the light. See **[Reading Light](controls-and-touch.md#reading-light)**.
- **Screen Edge Margin**: How much clearance to leave between the text and the edge of the glass — "Narrow" (default, the existing behaviour), "Medium" (+5 px) or "Large" (+10 px). Useful where the case comes close to the live pixels, as on the LilyGo T5 S3. Pages re-flow when it changes.
- **Time to Sleep**: Slider from 0 (Never) to 60 minutes; sets the inactivity period before the device sleeps. Whatever is set here, the reader says when its battery is down to 15 % and to 5 %, and goes to sleep by itself when it is empty. It also wakes then, for about two minutes at a time, until you charge it.
- **Power Off on Timeout**: Whether the reader powers off after that time instead of sleeping. "OFF" (default) / "ON". What that does on each device: **[Power Off](controls-and-touch.md#power-off)**.
- **Sleep Screen**: Which sleep screen to display when the device sleeps — "Dark" (default), "Light", "Custom", "Cover", "None", "Cover + Custom", "Page Overlay", or "Quick Resume". See **[Sleep Screen](home-and-library.md#sleep-screen)** for full descriptions and custom image setup.
- **Sleep Screen Cover Mode**: How to display the cover image — "Fit" (default — scale to fit, white borders) or "Crop" (scale and crop to fill the screen).
- **Sleep Screen Cover Filter**: Filter applied to the cover image:
  - "None" (default) — Grayscale
  - "Contrast" — Black & white: grays become a pattern of black and white dots, the darkest shades solid black and the lightest solid white
  - "Inverted" — The same black & white picture, inverted
  - "Adaptive" — Stretches the picture between its own darkest and lightest points
  - "Equalize" — Spreads the tones by how much of the picture carries them; stronger than Adaptive, and the better choice for a mostly dark cover with a small bright title
- **Sleep Screen Info Overlay**: When the device sleeps from a book, a band along the bottom of the sleep image with the book's title, author and progress (chapter, page and percentage, counted as the status bar counted them when you closed the book): "Off" (default), "White", "Gray", "Black".
- **Sleep Image Selection**: How to cycle through images in the Custom sleep screen — "Random" (default) or "Sequential".
- **Quick Resume on Timeout**: Whether an inactivity auto-sleep enters Quick Resume (leaving the current page on screen and resuming straight into it on wake) even when **Sleep Screen** is set to another mode. "OFF" (default) / "ON".
- **Hide Battery %**: Where to suppress the battery percentage in the status bar — "Never" (default), "In Reader", "Always".
- **Screen refresh** (submenu): Settings for screen refresh behaviour while reading:
  - **Refresh Frequency** — Slider (0 = Never, up to 60): how many pages' worth of change the screen collects before a full refresh clears its ghosting. Menus count too, by how much of the screen they change: their full refresh comes when you open another screen or change tab, never while you move through a list.
  - **Refresh After Image Pages** — Whether to do an extra refresh after pages containing images. Not after images shown in Black & White (see **Images**). It also covers menus: when you leave a screen with covers or pictures for one that does not show them in the same place (Home to Settings, for example), that change gets a full refresh, so no trace of the covers is left. Moving through Home or a list of covers stays quick. Off by default on the BOOX Picco, where that refresh takes the whole page through black, so an illustrated book would flash on every turn; the Picco clears a picture's gray on the next page without it.
  - **Thorough Full Refresh** — Xteink X3 only. Whether the full refresh of menus and screen changes (opening Settings from Home, going from a book back to Home) uses the panel's thorough refresh, the one sleep screens and **Repair Screen** use: it takes about 2.2 seconds instead of about 0.7 and flashes longer, and it keeps whites from darkening or turning blotchy over time. After heavy use the X3 also does one by itself, once nothing but the clock has changed on the screen for 15 minutes: a full refresh made right after heavy use may not last. It needs a **Time to Sleep** of more than 15 minutes, or Never. Turn it off for quicker screen changes if your screen stays clean without it. The refresh the reader does every few pages (**Refresh Frequency**) stays as it is. "ON" (default) / "OFF".
- **Sunlight Fading Fix**: Software fix for white X4 models that may fade in direct sunlight. "OFF" (default) / "ON".

### User Interface

- **UI Theme**: Visual theme for the device UI:
  - "Classic" — The original theme
  - "Lyra" — Rounded elements and menu icons
  - "Lyra Carousel" — Lyra with a full cover carousel on the Home Screen
  - "Lyra Tiles" (default) — Lyra with a large card for the book you are reading and big labelled tiles for the screens you open most
- **UI Font Size**: Text size for menus, headers and lists: "Normal" (default) / "Large". The reader's own status bar is not affected.
  - On the X3 and X4 a new **UI Theme** or **UI Font Size** shows when you leave Settings; on every other device at once, in Settings.
- **Dark Mode**: White text on black, in the reader and every menu. Pictures, covers and QR codes keep their own colours; sleep screens and the image viewer show as usual. Text anti-aliasing and the gray shades of pictures are off while it is on (except anti-aliased text in the EPUB reader on the LilyGo T5 S3), and the screen clears its ghosting twice as often as **Refresh Frequency** says. "OFF" (default) / "ON". On a device with a reading light the choices are "Off" / "On" / "Scheduled": **Dark From** and **Dark Until** (in half-hour steps, shown under Scheduled) set the hours, which may run past midnight. The switch happens with the next page turn or screen change after the hour, never in the middle of one, and the device does not wake for it. On the BOOX Picco the slide switch can turn Dark Mode on and off instead of the light (**Slide Switch** under **[Controls](#controls)**). On any device a key or gesture bound to **Toggle Dark Mode** does it from any screen; under Scheduled that holds until the dark hours next start or end.

  <img src="../images/reader/dark-mode.png" width="220" height="330" alt="A page of Pride and Prejudice in Dark Mode on an Xteink X3: white serif text and white status bar on a black background.">

- **Home screen** (submenu): **Layout** picks Lyra Tiles' Home: "Reader" (default), "Dashboard", "Gallery" or "Custom". The other themes use the switches below it: which entries sit on the Home screen; the rest move behind **More**. The switches are hidden while the theme is Lyra Tiles, which does not use them. See **[Home Screen](home-and-library.md#home-screen)**.
- **Show Busy Indicator**: Shows a small hourglass in the middle of the screen when a button press starts a screen change that takes a second or more, such as opening or leaving a book, so you can tell the press was received. It is left out in Dark Mode. The row is missing on a Seeed reTerminal Sticky whose screen cannot refresh in the background: there the hourglass would only hold the change up. "ON" (default) / "OFF".

---

## Reader

### Orientation

- **Reading Orientation**: Screen orientation for reading — "Portrait" (default), "Landscape CW", "Inverted", "Landscape CCW".
- **Auto-Rotate** *(X3, X4 Classic and BOOX Picco)*: The reader turns to the way you hold the device. Turn it a quarter round, or upside down, and hold it there for a moment: the page follows. Lying flat or held near a diagonal, it keeps its orientation, and the quick flick of **Tilt Page Turn** does not turn it. An orientation you choose by hand stays until you hold the device a new way, or until it has slept. Turning between upright and sideways lays the chapter out again; a layout the book has had before comes back at once. EPUB, TXT and Markdown books turn; XTC books are made for one orientation and do not. Also on the reader bars' **Orientation** tab and, on the BOOX Picco, in the light panel. "OFF" (default) / "ON".

### Fonts & Font Manager

**Reader Font** (submenu):

- **Font Family**: Font used for EPUB, TXT and Markdown books. Includes built-in fonts (Serif, made from Adobe's Source Serif 4, and Noto Sans) plus any TrueType (`.ttf`) or OpenType (`.otf`) fonts and `.cpfont` fonts installed on the SD card, by name. With more than about 40 families on the card, the reader keeps their list in a small file there; if the card has no room for it, the list ends early and its last row says so. To add a TrueType or OpenType font of your own, use **Upload a font** in the web interface's Font Manager (see the [Web Interface Guide](../webserver.md#8-font-manager)): the reader draws it at every size. A TrueType or OpenType font without a bold file draws bold text emboldened, and without an italic file draws italic text slanted.
- **Font Size**: For Serif and Noto Sans, 10pt to 26pt: 10pt to 18pt are typefaces designed at that size; 20, 22, 24 and 26pt are the 18pt face enlarged. For a TrueType or OpenType font, every size from 8pt to 26pt in steps of 1pt. For a `.cpfont` font on the SD card, the sizes its files were built at (the number in each file name: `MyFont_8.cpfont` is 8pt), then the standard sizes above its largest file, drawn from that file enlarged. A size the selected font does not offer, such as 11pt after switching from a TrueType font to Serif, is shown and drawn as the nearest size it does offer, and comes back when you switch back.
- **Backup Font**: The font that draws the characters your reading font lacks, such as Hebrew words in an English book. Everything else stays in your reading font. "Noto Sans" (default) is the built-in one, which helps a reading font from the card with accented Latin and Cyrillic letters; for other scripts choose a `.ttf` or `.otf` font on the card. No effect with a `.cpfont` reading font. Which font to choose for which script: **[Backup Font](languages-and-fonts.md#backup-font-characters-your-font-lacks)**.
- **Normalize Font Size**: Shows text the book sets only slightly larger or smaller than its body text (within 10%) at your font size. It also treats the size of the book's running text as your font size, so a book that shrinks or enlarges all its text reads at your size, with headings and small print in proportion. That size is measured from the first chapter laid out with enough text; a book whose size differs is laid out once more at that moment, keeping your place. It needs **Embedded Style** on. "ON" (default) / "OFF".
- **Text Anti-Aliasing**: Smooth grey edges on text. "Fast" (default) / "Two-Pass" / "OFF" on the X3, an X4 with an SSD1677 panel, the X4 Pro, the X4 Classic, the Murphy M3, the BOOX Picco and the EEGO A4; "ON" (default) / "OFF" on the other boards, whose screens draw both alike. The reader menu's settings and the quick overrides set it for one book.
  - **Fast** draws a text page and its grey edges in one refresh, so there is no second flicker when the grey arrives, and the edges stay on while you flip through pages quickly. The edges use one grey level instead of two. A page with images takes the two steps, unless **Images** is "Black & White".
  - **Two-Pass** shows the page first and adds its grey edges, in two grey levels, with a second refresh just after. The edges are skipped while you flip through pages quickly.
  - Fast and Two-Pass replace the former **One-Pass Anti-Aliasing** switch: an update turns anti-aliasing that was on into Fast, whatever One-Pass Anti-Aliasing said, and a book set to "ON" in the reader menu into Fast too. Choose Two-Pass to keep the two steps.
- **Text Darkness**: Ink density for rendered text — "Normal", "Dark" (default), "Extra Dark", "Maximum", "Lighter".

**Font Manager:**

- **Font Manager**: Downloads font families over Wi-Fi and deletes the ones you no longer use (see **[SD Font Preview](../sd-fonts-preview.md)** for visual samples of all 59 reading families). Each row shows the family, what it is for, and, until it is installed, its download size. **Download All** installs every missing family except the eight CJK ones (Japanese, Simplified Chinese, Traditional Chinese and Korean, each sans serif and serif, 1.6–7.0 MB), the twenty Indic ones (Noto Sans and Noto Serif for each of the ten scripts), the two Arabic ones (NotoNaskhArabic and NotoSansArabic), the two Hebrew ones (NotoSansHebrew and NotoSerifHebrew) and the two Myanmar ones (NotoSansMyanmar and NotoSerifMyanmar), 34 families in all: install your language's from its own row. Download All leaves out the **[language packs](languages-and-fonts.md#language-hyphenation-font--interface-packs)** too: the interface packs (ChineseUI, ChineseTradUI, JapaneseUI, KoreanUI), which draw book titles in those scripts outside a book, the **Language-** rows after the fonts, one per interface language (10–15 KB), and the **Hyphenation-** rows at the end of the list, one per language (0.2–206 KB): install your interface language's and the ones for your books from their rows. Deleting a hyphenation pack stops hyphenating that language's books. A CJK family is one file (Regular only) and an Indic, Arabic, Hebrew or Myanmar family a Regular and a Bold file, each drawn at every size. Leaving the Font Manager ends its Wi-Fi as described under **[Leaving a Wi-Fi Screen](transfer-and-sync.md#leaving-a-wi-fi-screen)**.

**Publisher Fonts:**

- **Publisher Fonts**: What of a book's own fonts the reader uses. Needs **Embedded Style** on; a book you give a font of its own in the reader menu's Font Family keeps it. The fonts are copied out of the book on its first open (the "Indexing" popup); fonts that are WOFF or WOFF2, font collections, or encrypted, are not used. A book font without a bold face draws bold text emboldened, and without an italic face draws italic text slanted. The reader menu's settings and the quick overrides set it for one book: Off keeps that book in your font, and the other choices give it its own fonts while the setting here is Off. A book whose fonts have not been copied out yet is opened again to copy them, on the page you were reading. With a `.cpfont` family as your reader font, a book drawn in its own body font and the next book drawn in your font take turns in the same font cache: each such switch rewrites it, so the book opens a few seconds later (on the X3 about 7 s for one font size, 13 s for a whole family).
  - **Off** (default): your font for everything.
  - **Body Text**: a book that embeds its body font as TrueType or OpenType is read in that font instead of yours.
  - **Accents**: your font for the body text, and the book's other fonts where it uses them: a heading, a dedication or a quotation set in a font of its own is drawn in it, and so is a word or phrase inside a paragraph (an emphasised name, a bit of inline code). The book's three most-used such fonts are drawn, beside a built-in font of yours (Serif, Noto Sans) or a TrueType or OpenType one from the card; beside a `.cpfont` font of yours, and for the book's other fonts, text in them takes the kind of font the book names after it: Noto Sans for sans-serif, Serif for serif. Text in plain `serif` or `sans-serif` gets that built-in font too, unless the body text is in that kind already; `monospace` stays your font.
  - **All Text**: Body Text and Accents together: the book's body font for the body text, and its most-used other fonts where the book uses them.
  - The TrueType and OpenType fonts the reader draws at once (yours or the book's body font, and the book's other fonts) are installed together, so moving between two books in fonts of their own, or between such a book and one without, installs them again (a few seconds; a font that stays first, such as yours, is not copied again). Together they must fit the font area; when they do not, the book's least-used other fonts are left out, one at a time. At most four are drawn at once, a **Backup Font** included.

### Layout & Spacing

**Layout Settings:**

- **Paragraph Alignment**: "Justified" (default), "Left", "Center", "Right", "Book Style". Sets how running text is laid out: what the book centres, or sets to the far side of the page, stays where it put it.
- **Vertical Text**: Whether a Chinese, Japanese or Korean book is set in vertical columns, read from top to bottom with the columns running from right to left. "Automatic" (default) sets a book vertically when it asks for it: its style declares vertical writing, or it declares no writing mode and turns its pages right to left. A book that declares left-to-right columns (`vertical-lr`) stays horizontal. "ON" sets every Chinese, Japanese or Korean book vertically and "OFF" none. Books in other languages are always set horizontally. The reader menu's settings and the quick overrides set it for one book. A vertical book turns its pages right to left (see **[Books That Turn Right to Left](reading.md#books-that-turn-right-to-left)**). A short run the book marks to be set across the column (CSS `text-combine-upright`, such as a two-digit chapter number) stands upright as one block in the space of one character. Limits for now: punctuation does not use the font's vertical forms (、 。 and small kana are moved to their place in the cell, but a wave dash 〜 is turned rather than mirrored); other Latin letters and digits run sideways (a book's `text-orientation` is not read), and so does a marked run too long to combine (more than four characters, more digits than the book allows, or wider than two characters); drop caps are not used in vertical text.

**Spacing** (submenu):

- **Top & Bottom Margin** and **Left & Right Margin**: The space above and below the text, and beside it, in Reading Mode (EPUB, TXT and Markdown): 5–40 px each, in 5 px steps, 5 by default. The top and bottom margins are never smaller than the status bar on their side. They replace the single Screen Margin, which applied to all four sides: an update gives both its value, so your pages stay as they were.
- **Line Spacing**: "80%", "85%", "90%", "95%", "100%" (default), "110%", "120%", "130%", "145%", "160%", "175%", "Book's Style". Each step is a percentage of normal spacing (100%): for most books a factor on the font's own line spacing (the built-in Noto Sans, whose own spacing is taller, takes slightly lower factors). For a Chinese, Japanese or Korean book the steps are a fixed distance between lines, whatever the font: 1.2, 1.3, 1.4, 1.5, 1.7, 1.85, 2, 2.2, 2.45, 2.7 and 3 times the text size; the CJK layout guides recommend 1.5 to 2. "Book's Style" uses the book's own line spacing where it sets one, never tighter than 95%, and 100% elsewhere. 95% to 130% are the former "Tight", "Normal", "Wide", "Extra Wide" and "Widest": an update keeps your choice, and your pages. The reader menu's settings and the quick overrides set it for one book.
- **Extra Paragraph Spacing**: "ON" (default) adds vertical space between paragraphs, and above and below a table or a picture, not between the lines of a paragraph (a line break in a poem or an address); "OFF" indents the first line of each paragraph instead (with **Paragraph Indent** on "Book's Style", where the book sets no indent of its own).
- **Paragraph Indent**: The first-line indent of running text: "None", "0.5 em", "1 em", "1.5 em", "2 em", "Book's Style" (default). An em is the size of the text. "Book's Style" keeps the book's indent, and indents by one em (two in a Chinese book) where the book sets none while **Extra Paragraph Spacing** is off; a paragraph that starts with its own full-width spaces gets no more. The other choices replace the book's indent, a zero one included, on justified paragraphs and those aligned to the start of the line, with **Extra Paragraph Spacing** on or off; "None" removes it. Only a paragraph's first line is indented, not the line after a line break; in right-to-left text the indent is on the right. Headings, centred text and text aligned to the end of the line, a paragraph beside a picture or a drop cap, and hanging indents (a first line that starts left of the others) keep the book's. The cells of a table drawn as a grid are never indented. A list item keeps an indent the book sets; the one em "Book's Style" puts before its marker goes under every other choice, so the marker starts at the list's edge. Preformatted text (a code block, a poem set line by line) is never indented under any choice, "Book's Style" included, unless the book sets the indent itself. Chinese and Japanese text stays on its grid of whole characters: "0.5 em" to "1.5 em" indent by one character, "2 em" by two.

### Images & Embedded Style

**Images** (submenu):

- **Images**: "Display" (default), "Placeholder" (show a box where the image would be), "Suppress" (skip images entirely), "Black & White". Black & White lays images out as Display does and draws them as black and white dots, which the reader dithers from the image at the size it is drawn. They get no grey step, so a page with images turns like a text page: no extra refresh after it (**Refresh After Image Pages**), and with **Text Anti-Aliasing** on Fast it goes out in one refresh. Text keeps its anti-aliasing. Switching between Display and Black & White does not lay the book out again. The reader menu's settings and the quick overrides set it for one book. On the **LilyGo T5 S3**, "Display" shows a page's JPEG and PNG pictures in shades of gray instead of black and white dots, and such a page comes up with a full refresh of the screen, so it flashes once; "Black & White" keeps the dots and no flash. Text pages are not affected. A GIF, and a picture that cannot be decoded again for the gray, keeps its dots. Each picture's gray version is kept in the book's cache on the card, made ahead of the pages that show it, so a page comes up sooner from its second showing on; **Clear Reading Cache** removes these files too.
- **Placeholder for large images**: Whether to substitute an explicit placeholder for images that are too large to display inline. "ON" (default) / "OFF".
- **Inline images:** A small image inside a paragraph, at most about two lines of its text tall (an icon, an image standing in for a letter the font lacks, a small formula, an emoji), is set in its line like a word: it wraps and is justified with the text, and sits on the baseline unless the book's `vertical-align` places it otherwise (middle, text-top, text-bottom, top, bottom, or a length such as `-0.2em` that raises or lowers it). A line holding one taller than the text is taller itself. In vertical text such an image (a gaiji, a rare kanji drawn as an image) is an upright character in its column, one character wide at most and centred across it. An ornament there (an image too wide or too flat for a character and at most about four lines high, as publishers put above and below a chapter's heading) also stands in the column, at its own size: the column is then as wide as the ornament. When the heading and its ornaments just miss fitting in one column, the ornaments are made smaller, down to the size of one character, so the heading stays in one piece. Larger images, images the book floats or sets as a block, and an image alone in its paragraph stay on a line of their own, centred, as do the images of a ruby. A page holds at most 16 images set in lines: a line that would bring it past that starts the next page. An image inside a link to a place in the book is listed in **Footnotes** with the link (as "[link]" when the link has no text of its own) and, on a touch screen, tapping the image follows the link, unless the image covers more than half the page, which leaves the page turns to the taps. An image linked to an image file, as Project Gutenberg links each picture to its full-size file, is not listed.

**Embedded Style:**

- **Embedded Style**: Use the EPUB's own HTML/CSS styling. "ON" (default) / "OFF".
  - Text the book sets to keep its spacing (program code in a `<pre>` block, or CSS `white-space: pre`, `pre-wrap` or `break-spaces`) keeps its runs of spaces, its indentation and its line breaks, a tab running to the next stop of four spaces. It is neither justified nor hyphenated, and the reader's paragraph indent leaves it alone. A line too long for the screen wraps after one of its spaces, and a word wider than the screen is cut at the edge, without a hyphen. `white-space: pre-line` keeps the line breaks only; `nowrap` wraps like any text, since a line the screen cannot hold would be lost past its edge. A `<pre>` block keeps its spacing with Embedded Style off too.
  - Text the book asks to have in capitals, in small letters or with a capital to each word (CSS `text-transform`) is set that way.
  - A drop cap the book sets — a large first letter it floats left or one it asks for with CSS `initial-letter` (on the paragraph's first element or its `::first-letter`, also inside `@supports (initial-letter: ...)`) — stands beside the first lines of its paragraph. With `initial-letter` it spans as many lines as the book says, whatever size the book gives the letter: at most six, and fewer where it would take more than half the column. A raised or sunken cap stands above the first line or sits lower, as the book asks. There is no drop cap in right-to-left or vertical text, in a list item or a table, or in a paragraph straight after one with a drop cap.
  - With Embedded Style on, a block the book draws with a border or a background colour (a sidebar, a note, a letter, a code box) is framed on the page: its borders solid, double, dotted or dashed, in black and up to 3 px wide, and its background as a light gray shade, a dark one too, since the text stays black. A box that runs over a page break is left open at the break. Borders and backgrounds inside table cells and on words within a line are not drawn.

### Hyphenation, Dictionary, Aids & Status Bar

- **Hyphenation**: Automatic hyphenation while reading. "ON" / "OFF". Headings are never hyphenated. English is hyphenated out of the box; every other supported language needs its **[hyphenation pack](languages-and-fonts.md#hyphenation-packs)** from the **Font Manager** (32 languages: German, French, Spanish, Italian, Portuguese, Polish, Swedish, Russian, Ukrainian, Dutch, Czech, Danish, Slovenian, Lithuanian, Catalan, Belarusian, Finnish, Turkish, Hungarian, Greek, Hindi, Marathi, Sanskrit, Bengali, Assamese, Punjabi, Gujarati, Odia, Tamil, Telugu, Kannada and Malayalam). A book in a language without its pack is laid out without hyphenation. The reader picks the pack by the book's language, as its metadata names it. In the Indic languages a line breaks between syllables, without a hyphen. On the X3 and X4 the first book in a language copies its pack into the reader's flash once ("Preparing hyphenation...", about a second for German); a pack installed from the Font Manager is copied there and then. Packs that CrossInk put in `/.crossink/hyphenation/` are used too. With **Hyphenation** on, the reader offers a missing pack itself when you open a book, change **Language**, or return Home (for CJK, offering the language's interface pack instead).
- **Avoid Widows & Orphans**: End a page early rather than leave a paragraph's first line alone at its foot, or its last line alone at the top of the next page. "ON" (default) / "OFF". With a large font few lines fit on a page, and a page can end up to two lines short; turn it off to fill every page. Vertical text always fills its pages; the setting applies to horizontal pages. Headings keep with the text that follows them either way.
- **Page Fill**: Spread the space left at the foot of a full page between its lines, so that pages end at the same height. "ON" / "OFF" (default). Each gap between two lines grows by at most an eighth of a line; a page that would need more stays as it is, and so do the last page of a chapter and a page before a break the book sets. The words on a page do not change, so bookmarks and page numbers stay where they are. It applies to horizontal pages (idea from [CrossInk](https://github.com/uxjulia/CrossInk)).
- **Dictionary**: Select an installed StarDict dictionary from `/dictionaries` (or **None** to disable lookups). See **[Dictionary](../dictionary.md)**.
- **Create fallback for invalid TOC**: Generate a table of contents from headings when the EPUB has an invalid or missing TOC. "ON" (default) / "OFF".
- **Reading Aids** (submenu):
  - **Bionic Reading**: Bold the first half of each word to guide the eye. "ON" / "OFF".
  - **Guide Dots**: Draw a small dot centered in the space between words to guide the eye along the line (idea borrowed from [CrossInk](https://github.com/uxjulia/CrossInk)). "ON" / "OFF".

  | Normal | Bionic Reading | Guide Dots |
  | --- | --- | --- |
  | <img src="../images/reader/aids-normal.png" width="220" height="154" alt="A passage of Pride and Prejudice on an Xteink X3 with Reading Aids off."> | <img src="../images/reader/aids-bionic.png" width="220" height="154" alt="The same passage with Bionic Reading on: the opening letters of each word are set in bold."> | <img src="../images/reader/aids-guide-dots.png" width="220" height="154" alt="The same passage with Guide Dots on: a small dot sits centered in every space between words."> |

- **Inline Footnote Previews**: Preview the start of each footnote in brackets inline right after its mark in the text. "OFF" (default) / "ON".
- **Customise Status Bar**: Opens a submenu to configure every element of the reading status bar individually: status item position (Top / Bottom), chapter page count, **Printed Page Number** (default ON — shows the printed edition's page number in brackets when the book includes one), book progress percentage, title display (Book / Chapter / Hidden), battery, clock, **Clock Position** (Left / Right, shown when **Use Clock** is on), and upper and lower progress bars (Book / Chapter / Hidden, with thickness). The chapter page count and the Chapter progress bar cover the whole chapter as the table of contents lists it, even when the book splits that chapter into several files (many light novels start a new file at every illustration). A `~` before the total means part of it is still an estimate; it firms up as the rest of the chapter is laid out. The page a book or chapter opens on is shown before the chapter is laid out to its end; a page of text keeps its `~` until you turn the page. On/off items are switches; the others step to their next value with **Confirm**. The preview under the list shows the result.

  <img src="../images/settings/status-bar.png" width="240" height="360" alt="The Customise Status Bar screen on an Xteink X3: toggles and selectors for Status Items Position, Chapter Page Count, Printed Page Number, Book Progress Percentage, Title, Battery, Clock, Clock Position, and Upper and Lower Progress Bars, with a live Preview box at the bottom showing battery, clock, chapter title, printed page, chapter page, percentage and progress bar.">

- **Reading Profiles**: rename or delete your [reading profiles](reading.md#reading-profiles), or make one the [default](reading.md#defaults) for a file type, a language or both. The list shows what each is the default for. You make one while reading, with **Save to Profile**.

---

## Controls

Every row under **Settings → Controls** is listed below, with full walkthroughs, zone diagrams and per-device details in **[Buttons, Touch, Remotes & Reading Light](controls-and-touch.md)**:

- **Remap Front Buttons**: Reassign the four bottom-edge physical keys (Back, Confirm, Left, Right). See **[Remap Front Buttons](controls-and-touch.md#remap-front-buttons)**.
- **Bluetooth Remote**: Pair a Bluetooth LE page turner, teach custom keys, swap keys, and manage paired remotes. See **[Bluetooth LE Remote](controls-and-touch.md#bluetooth-le-remote)**.
- **Button Actions**: Independently bind Short, Double and Long Press actions for every logical button (Back, Confirm, Left, Right, Up/Page Back, Down/Page Forward, Power). See **[Button Actions](controls-and-touch.md#button-actions)**.
- **Page Turn Buttons**: "Follow Book" (default) or "Fixed" — whether Left/Right buttons and swipe zones reverse in RTL and vertical books. See **[Page Turn Buttons](controls-and-touch.md#page-turn-buttons-rtl-follow-book)**.
- **Button Actions Overview**: Read-only table of all current short/double/long button bindings. See **[Button Actions Overview](controls-and-touch.md#button-actions-overview)**.
- **Touch Lock** *(touch devices only)*: Turn touch off everywhere but in the light panel, books included ("OFF" default / "ON"). See **[Turning Touch Off](controls-and-touch.md#turning-touch-off)**.
- **Touch Navigation** *(touch devices only)*: Enable/disable touch outside a book ("ON" default / "OFF"). See **[The Two Master Switches](controls-and-touch.md#the-two-master-switches)**.
- **Touch Page Turn** *(touch devices only)*: How the reading page turns pages by touch — "Tap Zones" (default), "Tap Zones (Inverted)", "Swipe", "Tap Zones + Swipe", "Off". See **[The Reading Page: Taps and Holds](controls-and-touch.md#the-reading-page-taps-and-holds)**.
- **Tap Action** *(touch devices only)*: "Activate immediately" (default) or "Select, then activate" for list rows. See **[Menus, Lists and Everything Outside a Book](controls-and-touch.md#menus-lists-and-everything-outside-a-book)**.
- **Gesture actions** *(touch devices only)*: Reassign every swipe, tap, long tap, corner hold, pinch and rotation gesture. See **[Touch Controls](controls-and-touch.md#touch-controls)**.
- **Gesture overview** *(touch devices only)*: Read-only live diagram of your current tap, hold, swipe and two-finger assignments.
- **Slide Switch** *(BOOX Picco only)*: "Reading Light" (default), "Dark Mode", "Nothing" or "Touch" (Touch Lock). See **[Slide Switch](controls-and-touch.md#slide-switch-boox-picco)**.
- **Tilt Page Turn** *(X3, X4 Classic and BOOX Picco)*: Turn pages with a flick of the device (direction and left/right actions). See **[Tilt Page Turn](controls-and-touch.md#tilt-page-turn-x3-x4-classic-boox-picco)**.

---

## System

### Language, Keyboards & File Visibility

- **Language**: Set the system language. The interface is translated into 32 languages, among them Greek, Hebrew, Arabic and Persian. Hebrew, Arabic and Persian text reads right to left, while the menus keep their left-to-right layout and the arrows point the way the buttons sit. Every language but English reads its pack from the card: picking one whose pack is missing offers to download it (see **[Interface Languages](languages-and-fonts.md#interface-languages)**), and until it is there the interface stays in English.
- **Keyboard Layouts**: Which layouts the on-screen keyboard offers, each named in its own language: English (QWERTY), Français (AZERTY), Deutsch (QWERTZ, with ä, ö, ü and ß), Español (with ñ), ЙЦУКЕН for Русский, Українська, Беларуская and Қазақша, and עברית (Hebrew), العربية (Arabic) and Ελληνικά (Greek). Press **Confirm** on a row to switch it on or off. Until you change anything here, the keyboard offers your system language's layout plus English (a Greek, Hebrew or Arabic interface opens on its own layout; Persian, which has no layout of its own, on English). Any other layout is offered once switched on here.
  - Once two or more layouts are on, the keyboard shows a globe key that switches to the next one.
  - One Latin layout always stays on, because web addresses and passwords need one; its row then reads "Default" and cannot be switched off.
  - On the keyboard, hold **Confirm** on a key (or long-press it on a touch screen) for its alternate letter, such as an accented one, Ukrainian ґ, the extra Kazakh letters or a Greek vowel with its accent (ά έ ή ί ό ύ ώ; ΐ and ΰ on the ϊ and ϋ keys), or for the other case. Holding **Confirm** on Delete clears the whole text. Shift applies to the next letter only, and `-`, `=`, `.` and `,` are on the symbols page (**?123**).
  - Text that starts with a Hebrew or Arabic letter runs right to left in the entry field, and in cursor mode **Left** and **Right** move the cursor the way the text runs.
- **File Visibility** (submenu):
  - **Show Hidden Files**: Show files and folders whose names start with `.`, in the Library's Books tab, All Files and the web interface's file manager. The Library never lists the reader's own `.crosspoint` folder or the card's system folders. "ON" / "OFF".
  - **Show File Extensions**: Show file extensions in the Library, All Files and the web interface's File Manager. "ON" / "OFF".
  - **Book view**: How the Library's [Books](home-and-library.md#books-tab) tab shows books — "Filenames" / "Details" / "Covers".

### Network

- **WiFi Networks**: Add, remove, and connect to Wi-Fi networks. If Wi-Fi was switched on here, leaving the screen returns to Settings (after a quick restart on the X3 and X4; see **[Leaving a Wi-Fi Screen](transfer-and-sync.md#leaving-a-wi-fi-screen)**).
  - Whenever the reader needs Wi-Fi, it first tries the network it last connected to, then any other saved network in range, strongest first. While it does, **Back** cancels and **Confirm** stops it and shows the network list.
  - To join a network that does not broadcast its name, choose **Add hidden network...** at the end of the list and type its name (SSID). A password saved for that name is reused; otherwise you are asked for one (leave it empty for an open network). While it connects, **Back** abandons the attempt and returns to the list.
  - The reader keeps up to 8 networks. With 8 saved, it still connects to another one but does not keep its password, and says so. Forget a network first: select a saved one in the list and press **Options**, or use **Wi-Fi networks** on the [web settings page](transfer-and-sync.md#web-settings-wi-fi--opds), which lists those out of range too.
- **KOReader Sync**: Configure and authenticate KOReader progress sync. See **[KOReader Sync](transfer-and-sync.md#koreader-sync)**.
- **OPDS Servers**: Manage OPDS libraries. See **[OPDS Catalogs](transfer-and-sync.md#opds-catalogs)**.

### Tools

- **Clock Settings** (submenu):
  - **Use Clock**: Show the clock. "ON" / "OFF". The X4 has no clock chip: with Use Clock on, it stays powered while it sleeps to keep the time, which uses more battery. With it off, the X4 does not know how long it slept. Whenever it has lost the time, the clock shows "--:--" until the next Wi-Fi connection.
  - **Clock Format**: "24h" / "12h".
  - **First Day of Week**: The day the calendar and the week's reading on the Home screen start on — "Monday" (default) / "Sunday" / "Saturday".
  - **Timezone**: Pick your timezone from a full-screen list of 86: named places and regions that follow their own daylight-saving rules, fixed UTC offsets for anywhere the list misses, and plain UTC.
  - **NTP Server**: Custom NTP time server asked first when syncing the clock over Wi-Fi; leave empty to use the built-in servers.
  - **Detect Timezone**: Auto-detect timezone via IP geolocation (requires Wi-Fi).
  - **Sync Time**: Sync the clock via NTP (requires Wi-Fi). On a network that blocks NTP, a clock that has lost the time is set from a web server instead, right to about a second. Afterwards it returns to Clock Settings, after a quick restart on the X3 and X4, like every other screen that uses Wi-Fi. The X4 has no clock chip, so it also syncs by itself each time a screen connects to Wi-Fi (File Transfer, OPDS Browser, Weather and so on). To set the clock without opening this menu, give a button or gesture the **Sync Time** action under **[Button Actions](controls-and-touch.md#button-actions)** (a double press of Power, for example): it joins Wi-Fi, sets the clock, and **Back** returns to your book, or to Home. With **Use Clock** off, the X4's clock stops while the reader sleeps, so one press after waking sets it again. The action does nothing while a screen that uses Wi-Fi is open.
- **Weather Settings**: Configure the Open-Meteo weather panel shown on the Home Screen and the **[Weather Screen](home-and-library.md#weather-screen)**. **Location** searches for a city: pick one of the matches with **Confirm**, or press **Back** to keep the current location. A search with no matches says so instead of returning silently.
- **All Files**: Browse every file on the SD card, not just books: images, cover and `.opf` files, firmware images and anything else. It works like the Library's [Books](home-and-library.md#books-tab) tab: **Confirm** opens a book or image, and on any other file it opens the menu, where you can **Move to folder** or **Remove** it. Images offer **Set Sleep**, which makes the image your sleep screen. Moving or removing a book here moves or removes that file only, not the cover and `.opf` beside it. **Back** at the top folder returns to Settings.

### Maintenance & Reading Stats

- **Skip HTTPS validation (risky)**: Skip TLS certificate verification on HTTPS servers (useful for self-hosted OPDS or KOReader sync servers with self-signed certificates; less safe). Firmware update downloads from GitHub always verify certificates regardless. "OFF" (default) / "ON".
- **Clear Reading Cache**: Clear every book's cache on the SD card: its index, laid-out chapters, images and covers, which the reader builds again the next time the book is opened. It asks **Keep bookmarks and reading progress?** **Keep** leaves each book's reading position, bookmarks, link **Back** history and its own settings (those set for **This book** on the reader bars or in the reader menu), so a book opens again where you left it, as you left it. **Reset** deletes those too, and the books' entries leave **Bookmarks**. **Cancel** (or **Back**) clears nothing. **Delete Book Cache**, in the Library's options and in the reader menu, does the same for one book and asks the same question.
- **Repair Screen**: Clears ghosting left behind by fast page refreshes, by driving every pixel hard between black and white several times. Takes about 20 seconds and deletes nothing. A maintenance action, not a fix for ghosting while you read.
- **System Information**: Display device info (firmware version, hardware, memory, SD card; on an [experimental board](getting-started.md#experimental-boards), **Board support: Experimental**; on a reader whose maker locked something in its chip for good, **Locked** with what it is, such as "USB serial, USB flashing"). Boards with a battery fuel gauge also show remaining / full / design capacity (mAh) in the Battery section (labelled **Left / full / design**). SD card space is refreshed on demand by pressing **Confirm** (the default; can be amended individually under **Settings → Controls → Button Actions**). When it runs to more than one page, the header shows the page ("1 / 2") and the page buttons move between pages, wrapping round at the ends. How many pages there are depends on the orientation.
- **Reading Statistics**: View reading stats (streaks, time read, pages/min, per-book ETA, sparkline history). Also on the Home screen as **Reading Stats**. **All books** has two tabs: **Most read** lists the books by reading time, the most first, and **Recent** by when you last read them, the latest first; a book only ever read while the reader did not know the time comes last. The list opens on the tab you left it on, until the reader sleeps or restarts. To forget one book, open it under **All books** and press **Confirm** (**Remove**); its reading time comes out of the totals and the book file itself is untouched. Not offered for the book you currently have open. The reader keeps the history of 100 books: with the next new one, the book you have not read for the longest time leaves the list, and its reading time stays in the totals. The web dashboard's **Stats** page has the same **Remove from stats** button in each book's expanded row. The **Days** button opens a list of every day you read on, the latest first, with the time you read that day, as far back as the reader's history goes (400 reading days). On a touch screen, tapping the **Last 30 days** chart opens the list on the day you tapped.
- **Minimum Session Time**: A reading session shorter than this is not counted: not its time, pages, progress, day toward your streak or "last read". A book the reader opens again at start-up and that you leave a few seconds later leaves no trace. A session that runs past midnight is measured as a whole. "Off" / "10 s" / "30 s" (default) / "1 min" / "2 min".
- **Idle Time Threshold**: The most time one page counts toward your reading. A page you stay on longer, or a book left open until the reader goes to sleep, counts only this much: the rest is idle time. "30 s" / "1 min" / "90 s" (default) / "2 min" / "5 min" / "10 min".

### System Update

- **Check for Updates**: Check for and download Witch Reader firmware updates over Wi-Fi. When a newer release is found, the question to update shows the release's title and the first few lines of its release notes, so you can see what it brings before you install it. The download is always checked against the certificate of GitHub's servers (**Skip HTTPS validation** does not apply), and the firmware against the SHA-256 checksum the release lists, before the reader switches to it. When the firmware is up to date, or you decline its update, the same screen goes on to the [language and hyphenation packs](languages-and-fonts.md#language-hyphenation-font--interface-packs) on the card: a line under the versions says they are up to date, or how many have an update, and then asks whether to update them now. **Update** installs them in the Font Manager, which returns to Settings when you leave it. A pack has an update when its size or its checksum differs from the Font Manager's list, so the interface language pack the reader wrote to the card on its first start after 2.40 or 2.41RC is offered as an update too. Leaving this screen ends its Wi-Fi as described under **[Leaving a Wi-Fi Screen](transfer-and-sync.md#leaving-a-wi-fi-screen)**; after a firmware update the reader restarts into it.
- **Include Beta Updates**: Whether to include release-candidate builds in update checks. "ON" / "OFF".
- **SD Card Firmware Update**: Flash a firmware `.bin` file from the SD card. Press **Confirm** on a file to flash it. The **Options** button hint in the file picker opens a smaller menu than the Library's: the sort and visibility options, **Search**, **Search all folders**, and **Remove** to delete a `.bin` you no longer need. Use the release's `firmware*.bin` here, not a `full-install-*.bin`.

These updates replace the firmware only. The device's boot loader and partition table stay as they are. A new version that does not get as far as its first screen gives way to the one before it (see **[An Update That Does Not Start](troubleshooting-and-limitations.md#an-update-that-does-not-start)**). If the interface stays in English although your language's pack is on the card (an X4 Pro updated from its original firmware), when an X3 or X4 says it runs in [emergency mode](troubleshooting-and-limitations.md#emergency-mode-on-the-way-to-home-x3-x4), or when a release brings your device a new boot loader (see [the list below](#devices-that-need-one-full-install-for-260)), use the **Full install** of the [Witch Reader flasher](https://jpirnay.github.io/witchhunt-reader/) once, from a computer. It keeps the SD card. The page lists what it resets in the device's own memory.

A **BOOX Picco** installed with the flasher's **Update only** keeps Onyx's partition table, which has room for one firmware only: there is nowhere to put an update while the running one is in use, so **Check for Updates**, **Include Beta Updates** and **SD Card Firmware Update** are not offered, and each update comes from the flasher's **Update only** again. A Picco given Witch Reader's partition table with the **Full install** updates itself like the other devices. See the [README](../../README.md#installation) for the choice between the two.

#### Devices That Need One Full Install for 2.60

The boot loader is the small program that starts the firmware. In 2.60 it changed on five devices: it reads the firmware from the chip's memory over four lines instead of two, so a chapter that has not been laid out yet is ready 15 to 31 % sooner. Page turns stay about as fast as they were. An update over Wi-Fi, from the card or with the flasher's **Update only** does not replace the boot loader.

| Device | Full install for 2.60 | A chapter laid out, before → after |
| --- | --- | --- |
| Xteink X4 Pro | **Once** | 3.65 → 2.5 s |
| Murphy M3 | **Once** | 3.4 → 2.4 s |
| BOOX Picco with Witch Reader's partition table | **Once** | 2.65 → 1.85 s |
| EEGO Reader A4 | **Once** | 3.8 → 2.9 s |
| Xteink X4 Classic | **Once** | 4.5 → 3.8 s |
| BOOX Picco with Onyx's partition table (**Update only**) | Not needed: Onyx's boot loader already reads over four lines | |
| LilyGo T5 S3 | Not needed: it had this boot loader before | |
| Xteink X3, Xteink X4 | Not needed: their boot loader is the one of 2.58. If yours was never given a **Full install**, one brings the faster wake | |
| Seeed reTerminal Sticky (experimental) | Not needed: its boot loader did not change | |

- **Before:** nothing to save. Books, reading places, settings, Wi-Fi networks and fonts are on the SD card, which the flasher does not touch.
- **How:** open the [Witch Reader flasher](https://jpirnay.github.io/witchhunt-reader/) on a computer, connect the reader over USB and choose **Full install**. The page lists what it resets in the device's own memory.
- **If you skip it:** everything works, only the faster chapter layout is missing. You can do it at any later time, with any release from 2.60 on. Later updates need no Full install again.

The times are single chapters on one device each, with the same firmware under the old and the new boot loader.

#### Going Back to an Earlier Release

To go back to an earlier release, pick it under **Release** in the flasher: it offers the latest release and the four before it, and under **Show pre-releases** any newer pre-release. Settings added after the release you go back to are dropped when it saves the settings, so after the next update they may be back at their defaults. Going back from 2.60 to 2.58 or older opens `.txt` and `.md` files at a wrong place, because 2.60 stores their place in another form: copy the folder `.crosspoint` from the card to a computer before you update if you may go back, and put it back afterwards. On a device in the list above, use **Full install** for the older release too: it brings that release's own boot loader. An older release under the new one has not been tested on these devices.

---

[← Previous: Languages, Scripts & Fonts](languages-and-fonts.md) · [User Guide](../../USER_GUIDE.md) · [Next: Troubleshooting & Limitations →](troubleshooting-and-limitations.md)
